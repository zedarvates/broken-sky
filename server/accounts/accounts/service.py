"""The accounts service (server/README.md): HTTP on the IPv4 loopback, POST, a JSON body and a JSON answer.

Run by `run.py start`, never by hand: python -m accounts.service --home <home> --port 7700 --db-port 7701 [--test-logins]

Every answer is {"ok": true, "ask": n, ...} or {"ok": false, "ask": n, "why": "<code>"}. Besides the contract's codes,
"unavailable" (HTTP 503) means the database could not be reached; the call may be sent again.

Locks: a step that takes more than one row lock takes them in one order, the realm's row, then the hero's, then the
ticket's (enter, create, a ticket's use, a realm's hello, beat, save and leave), so two steps never wait on each
other. A ticket's age is read after the locks, with the database's clock at that moment, by one rule for every step
(fresh_sql).

A realm process names itself at its hello with an instance of its own choosing; every later call of the realm carries
it, and a call from a process that another hello has replaced is refused (realm_replaced) and changes nothing. Each
admission of a hero is a visit with a number of the realm's (1, 2, 3 ...); saves and leaves carry it, so a late call
of an earlier visit is not_here, and a beat frees only heroes whose visit it covers (upto: the realm asks again for a
ticket whose answer it lacks until it has it, so its upto always comes to cover every visit). After a restore every
realm has a new key, so no process from before it can call.
"""
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))

import argparse
import collections
import concurrent.futures
import contextlib
import datetime
import hashlib
import hmac
import ipaddress
import json
import logging
import logging.handlers
import os
import re
import secrets
import socket
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import psycopg
from psycopg.types.json import Jsonb

from . import staff, firewall, moderation, auth, limits, names, news, terms
from .auth import Refused
from .host import system
from .pg import Home, REALMS
from .proc import created_of, own_created

REPO = names.REPO
sys.path.insert(0, os.path.join(REPO, "server"))
from .odycer_market import Gateway
from .odycer_transport import AccountProvider, prepare_world_stream

LOOPBACK = LOCAL_IPV4

SCHEMA_VERSION = 6
SCHEMA = """
CREATE TABLE IF NOT EXISTS schema_version (version int NOT NULL);
CREATE TABLE IF NOT EXISTS accounts (
  id bigserial PRIMARY KEY,
  kind text NOT NULL,
  login text NOT NULL,
  created timestamptz NOT NULL DEFAULT now(),
  UNIQUE (kind, login)
);
ALTER TABLE accounts ADD COLUMN IF NOT EXISTS terms_revision text;
ALTER TABLE accounts ADD COLUMN IF NOT EXISTS terms_edition text;
ALTER TABLE accounts ADD COLUMN IF NOT EXISTS terms_at timestamptz;
CREATE TABLE IF NOT EXISTS sessions (
  token text PRIMARY KEY,
  account bigint NOT NULL REFERENCES accounts(id),
  created timestamptz NOT NULL DEFAULT now()
);
CREATE TABLE IF NOT EXISTS realms (
  id int PRIMARY KEY,
  name text NOT NULL,
  address text NOT NULL,
  lim int NOT NULL,
  build text NOT NULL,
  hello_at timestamptz NOT NULL,
  last_beat timestamptz NOT NULL
);
CREATE TABLE IF NOT EXISTS realm_ai_names (
  realm int NOT NULL REFERENCES realms(id),
  name_key text NOT NULL,
  name text NOT NULL,
  PRIMARY KEY (realm, name_key)
);
CREATE TABLE IF NOT EXISTS heroes (
  id bigserial PRIMARY KEY,
  account bigint NOT NULL REFERENCES accounts(id),
  realm int NOT NULL REFERENCES realms(id),
  name text NOT NULL,
  name_key text NOT NULL,
  identity jsonb NOT NULL,
  level int NOT NULL DEFAULT 1,
  place text NOT NULL DEFAULT '',
  version bigint NOT NULL DEFAULT 0,
  sections jsonb NOT NULL DEFAULT '{}'::jsonb,
  created timestamptz NOT NULL DEFAULT now(),
  last_played timestamptz,
  online_realm int,
  online_since timestamptz
);
CREATE UNIQUE INDEX IF NOT EXISTS heroes_name_on_realm ON heroes (realm, name_key);
CREATE INDEX IF NOT EXISTS heroes_of_account ON heroes (account, realm);
CREATE INDEX IF NOT EXISTS heroes_online ON heroes (online_realm) WHERE online_realm IS NOT NULL;
CREATE TABLE IF NOT EXISTS tickets (
  token text PRIMARY KEY,
  hero bigint NOT NULL REFERENCES heroes(id),
  account bigint NOT NULL REFERENCES accounts(id),
  realm int NOT NULL REFERENCES realms(id),
  made timestamptz NOT NULL DEFAULT now(),
  used timestamptz
);
CREATE INDEX IF NOT EXISTS tickets_waiting ON tickets (realm) WHERE used IS NULL;
CREATE INDEX IF NOT EXISTS tickets_made ON tickets (made);
ALTER TABLE realms ADD COLUMN IF NOT EXISTS instance text NOT NULL DEFAULT '';
ALTER TABLE realms ADD COLUMN IF NOT EXISTS visits bigint NOT NULL DEFAULT 0;
ALTER TABLE realms ADD COLUMN IF NOT EXISTS draining boolean NOT NULL DEFAULT false;
ALTER TABLE heroes ADD COLUMN IF NOT EXISTS visit bigint;
ALTER TABLE tickets ADD COLUMN IF NOT EXISTS visit bigint;
CREATE TABLE IF NOT EXISTS realm_instances (
  realm int NOT NULL,
  instance text NOT NULL,
  PRIMARY KEY (realm, instance)
);
CREATE TABLE IF NOT EXISTS realm_receipts (
  realm int NOT NULL,
  instance text NOT NULL,
  operation text NOT NULL,
  fingerprint text NOT NULL,
  reply jsonb NOT NULL,
  PRIMARY KEY (realm, instance, operation)
);
CREATE TABLE IF NOT EXISTS guilds (
  id bigserial PRIMARY KEY,
  realm int NOT NULL REFERENCES realms(id),
  name text NOT NULL,
  name_key text NOT NULL,
  leader_hero bigint NOT NULL REFERENCES heroes(id),
  created timestamptz NOT NULL DEFAULT now(),
  UNIQUE (realm, name_key)
);
CREATE TABLE IF NOT EXISTS guild_members (
  guild bigint NOT NULL REFERENCES guilds(id) ON DELETE CASCADE,
  hero bigint PRIMARY KEY REFERENCES heroes(id) ON DELETE CASCADE,
  rank text NOT NULL DEFAULT 'member',
  joined timestamptz NOT NULL DEFAULT now()
);
CREATE INDEX IF NOT EXISTS guild_members_by_guild ON guild_members (guild);
"""

# A new process's visits go on from the database's clock in milliseconds, so a number is never given twice, even after
# a copy brought back an older counter.
VISITS_FROM_CLOCK = "floor(extract(epoch from clock_timestamp()) * 1000)::bigint"

PLAYER_PATHS = ("/login", "/news", "/terms", "/terms/accept", "/realms", "/heroes", "/name", "/heroes/create", "/enter", "/logout") + auth.PATHS + Gateway.paths
GUILD_ROUTES = (
    "/realm/guild/create", "/realm/guild/join", "/realm/guild/leave",
    "/realm/guild/kick", "/realm/guild/rank", "/realm/guild/info",
)
ROUTE_NAMES = PLAYER_PATHS + ("/realm/moderation", "/realm/hello", "/realm/beat", "/realm/line", "/realm/ticket", "/realm/save", "/realm/leave", "/realm/trade") + GUILD_ROUTES
LINE_NAME = re.compile(r"^[0-9a-f]{32}$")
SECTION_NAME = re.compile(r"^[a-z][a-z0-9_]{0,31}$")
TEST_LOGIN_NAME = re.compile(r"^[A-Za-z0-9_.-]{1,32}$")
# A realm process's instance: the time it started (milliseconds since 1970, UTC), a dash, and a random part of its own.
# A hello from a process that started before the realm's present one is refused, so a first hello of a process that
# has stopped since, late on its way, never replaces the one after it.
INSTANCE = re.compile(r"^(\d{13})-[A-Za-z0-9_.-]{8,48}$")


class Config:
    def __init__(self, a):
        self.home = Home(a.home, a.db_port)
        self.port = a.port
        self.players_port = a.players_port
        self.test_logins = a.test_logins
        self.ticket_s = a.ticket_seconds
        self.down_s = a.down_seconds
        self.grace_s = a.beat_seconds
        self.most = a.most
        self.limit = a.limit
        self.calls_a_second = a.calls_a_second
        self.max_body = a.max_body
        self.ready_file = a.ready_file
        self.home_checked = a.home_checked


def design(name):
    with open(os.path.join(REPO, "game", "Content", "BrokenSky", "Data", name), encoding="utf-8") as f:
        return json.load(f)


def line_name(ticket):
    """What a game says at a realm's door before its line is encrypted: it names the ticket and does not give it away."""
    return hashlib.sha256(b"line:" + ticket.encode()).hexdigest()[:32]


def line_key(ticket):
    """The key of that line (AES-256), made of the ticket itself: nothing more has to be kept."""
    return hmac.new(ticket.encode(), b"the line's key", hashlib.sha256).hexdigest()


class AccountGateway(Gateway):
    def login(self, name, password):
        result = super().login(name, password)
        with self.lock:
            link = self.links.get(result["session"])
        if link is None:
            raise OSError("World transport unavailable")
        prepare_world_stream(link.world.stream)
        return result

    def call(self, path, body, count_call):
        result = super().call(path, body, count_call)
        if not path.startswith("/uo/party"):
            return result
        # The first snapshot may be a push queued before the intent. The
        # ordered world stream answers our snapshot request before this ping.
        # receive() applies all intervening snapshots, including unchanged polls.
        key = body["session"]
        with self.lock:
            link = self.links[key]
        with link.lock:
            with self.lock:
                if self.links.get(key) is not link:
                    raise KeyError
            try:
                link.world.send(254)
                if len(link.world.receive(253, 4)) != 10 or link.world.party_view is None:
                    raise OSError("Missing party acknowledgement")
                return link.world.party_view
            except OSError:
                self.remove(key)
                raise


class App:
    """The calls, with no HTTP: handle(path, body, address) gives the answer's fields or raises Refused."""

    def __init__(self, cfg):
        self.cfg = cfg
        keys = cfg.home.keys()
        self.test_key = keys["test_login_key"]
        self.realm_keys = {int(k): v for k, v in keys["realm_keys"].items()}
        self.races = {r["id"] for r in design("races.json")["races"] if r.get("playable")}
        self.classes = {c["id"] for c in design("classes.json")["classes"]}
        self.conninfo = cfg.home.conninfo()
        self.accounts = auth.Accounts(cfg.home, self.db)
        self.odycer = AccountProvider() if os.getenv("BS_ODYCER_HOST") else None
        self.gateway = None
        self.pool, self.pool_lock = [], threading.Lock()
        self.db_slots = threading.BoundedSemaphore(limits.DB_MAX_CONNECTIONS)
        self.calls = collections.defaultdict(collections.deque)
        self.calls_lock = threading.Lock()
        self.calls_swept = time.monotonic()
        self.back = {}                                            # hero: (visit, when his player last asked to come in again)
        self.back_lock = threading.Lock()
        self.routes = {
            "/news": self.read_news, "/terms": self.read_terms, "/terms/accept": self.accept_terms,
            "/login": self.login, "/realms": self.realms, "/heroes": self.heroes, "/name": self.name,
            "/heroes/create": self.create, "/enter": self.enter, "/logout": self.logout,
            "/realm/moderation": self.realm_moderation,
            "/realm/hello": self.realm_hello, "/realm/beat": self.realm_beat, "/realm/line": self.realm_line,
            "/realm/ticket": self.realm_ticket,
            "/realm/trade": self.realm_trade, "/realm/save": self.realm_save, "/realm/leave": self.realm_leave,
            "/realm/guild/create": self.realm_guild_create,
            "/realm/guild/join": self.realm_guild_join,
            "/realm/guild/leave": self.realm_guild_leave,
            "/realm/guild/kick": self.realm_guild_kick,
            "/realm/guild/rank": self.realm_guild_rank,
            "/realm/guild/info": self.realm_guild_info,
        }
        with self.db() as c:
            if c.execute("SELECT to_regclass('public.schema_version') IS NOT NULL").fetchone()[0]:
                newest = c.execute("SELECT max(version) FROM schema_version").fetchone()[0]
                if newest is not None and newest > SCHEMA_VERSION:
                    raise SystemExit(f"the database's tables are of a later service (schema {newest}; this one knows "
                                     f"up to {SCHEMA_VERSION}): not started")
            c.execute(SCHEMA + auth.SCHEMA + moderation.SCHEMA + firewall.SCHEMA + staff.SCHEMA)
            if c.execute("SELECT count(*) FROM schema_version").fetchone()[0] == 0:
                c.execute("INSERT INTO schema_version VALUES (%s)", (SCHEMA_VERSION,))
            c.execute("UPDATE schema_version SET version = %s WHERE version < %s", (SCHEMA_VERSION, SCHEMA_VERSION))

        if manifest := os.getenv("BS_ODYCER_WORLD_MANIFEST"):
            self.gateway = AccountGateway(self.odycer, manifest)

    # ------------------------------------------------------------------------------------------- the database
    @contextlib.contextmanager
    def db(self):
        """A connection from the bounded pool (autocommit; a step of several is `with c.transaction():`)."""
        if not self.db_slots.acquire(timeout=limits.DB_WAIT_SECONDS):
            raise psycopg.OperationalError("database connection pool exhausted")
        conn = None
        try:
            with self.pool_lock:
                conn = self.pool.pop() if self.pool else None
            if conn is None or conn.closed or conn.broken:
                conn = psycopg.connect(autocommit=True, **self.conninfo)
            try:
                yield conn
            except psycopg.OperationalError:
                conn.close()
                self.drop_connections()
                raise
            finally:
                if conn is not None and not conn.closed:
                    if conn.broken or conn.info.transaction_status != psycopg.pq.TransactionStatus.IDLE:
                        conn.close()
                    else:
                        with self.pool_lock:
                            if len(self.pool) < 16:
                                self.pool.append(conn)
                                conn = None
                        if conn is not None:
                            conn.close()
        finally:
            self.db_slots.release()

    def drop_connections(self):
        """After the database went away: every idle connection is closed, the next call makes a new one."""
        with self.pool_lock:
            idle, self.pool = self.pool, []
        for conn in idle:
            try:
                conn.close()
            except Exception:
                pass

    # ------------------------------------------------------------------------------------------- the checks
    def handle(self, path, body, address, *, players=False):
        if players:
            if path not in PLAYER_PATHS:
                raise Refused("bad_request")
            if path == "/login" and body.get("kind") not in ("email", "odycer"):
                raise Refused("login_refused")
        if path in Gateway.paths:
            if self.gateway is None:
                raise Refused("odycer_unavailable")
            if path == "/uo/login":
                return self.accounts.odycer_login(self.odycer, body, address, self.gateway)
            try:
                return self.gateway.call(path, body, self.count_call)
            except KeyError:
                raise Refused("session_unknown") from None
            except ValueError:
                raise Refused("bad_request") from None
            except OSError:
                raise Refused("odycer_unavailable") from None
        if path == "/login" and body.get("kind") == "odycer":
            return self.accounts.odycer_login(self.odycer, body, address)
        if path in auth.PATHS or (path == "/login" and body.get("kind") == "email"):
            return self.accounts.handle(path, body, address)
        route = self.routes.get(path)
        if route is None:
            raise Refused("bad_request")
        if path.startswith("/realm/"):
            self.check_realm(body, address)
            if path in ("/realm/trade", "/realm/moderation") or (path in GUILD_ROUTES and "operation" in body):
                return self.realm_operation(route, path, body, address)
        elif "session" in body:
            self.count_call(body["session"])
        return route(body, address) or {}

    def count_call(self, session):
        """More than calls_a_second calls in one second from one session: too_fast."""
        if not isinstance(session, str):
            raise Refused("bad_request")
        if len(session) > 128:
            raise Refused("session_unknown")
        now = time.monotonic()
        with self.calls_lock:
            if now - self.calls_swept > 60:
                for s in [s for s, q in self.calls.items() if not q or now - q[-1] > 2]:
                    del self.calls[s]
                self.calls_swept = now
            q = self.calls[session]
            while q and now - q[0] >= 1.0:
                q.popleft()
            if len(q) >= self.cfg.calls_a_second:
                raise Refused("too_fast", retry_after=1)
            q.append(now)

    def check_realm(self, body, address):
        realm, key = body.get("realm"), body.get("key")
        if address != LOOPBACK or type(realm) is not int or not isinstance(key, str):
            raise Refused("realm_refused")
        want = self.realm_keys.get(realm)
        if want is None or not hmac.compare_digest(key.encode(), want.encode()):
            raise Refused("realm_refused")

    def read_news(self, body, address):
        return news.current(body.get("language"))

    def read_terms(self, body, address):
        return terms.current(body.get("language"))

    def accept_terms(self, body, address):
        with self.db() as c, c.transaction():
            account = self.account_of(c, body, accepting=True)
            return terms.accept(c, account, body.get("revision"))

    def account_of(self, c, body, *, accepting=False):
        s = body.get("session")
        if not isinstance(s, str):
            raise Refused("session_unknown")
        row = c.execute(
            "SELECT account, (last_used < clock_timestamp() - make_interval(secs => %s)) "
            ", a.kind, a.terms_revision FROM sessions JOIN accounts a ON a.id=sessions.account "
            "WHERE token = %s AND last_used > clock_timestamp() - make_interval(secs => %s)",
            (limits.SESSION_TOUCH_SECONDS, s, limits.IDLE_SECONDS),
        ).fetchone()
        if row is None:
            raise Refused("session_unknown")
        if not accepting and row[2] != "test":
            terms.require(row[3])
        if row[1]:
            c.execute("UPDATE sessions SET last_used = clock_timestamp() WHERE token = %s", (s,))
        return row[0]

    def realm_of(self, c, body):
        realm = body.get("realm")
        if type(realm) is not int or c.execute("SELECT 1 FROM realms WHERE id = %s", (realm,)).fetchone() is None:
            raise Refused("realm_unknown")
        return realm

    def identity(self, v):
        if not isinstance(v, dict) or set(v) - {"race", "sex", "class", "look"}:
            raise Refused("identity_refused")
        if not all(isinstance(v.get(k), str) for k in ("race", "sex", "class")):
            raise Refused("identity_refused")
        look = v.get("look", {})
        if (v.get("race") not in self.races or v.get("sex") not in ("female", "male") or
                v.get("class") not in self.classes or not isinstance(look, dict) or len(json.dumps(look)) > 4096):
            raise Refused("identity_refused")
        return {"race": v["race"], "sex": v["sex"], "class": v["class"], "look": look}

    def up(self):
        """SQL: the realm r is up (its last beat or hello is newer than down_s)."""
        return f"(NOT r.draining AND r.last_beat > clock_timestamp() - make_interval(secs => {float(self.cfg.down_s)}))"

    def fresh_sql(self, made="made"):
        """SQL: a ticket made at `made` may still be used. The one rule for its age: used by enter and by a ticket's
        use alike, read with the clock at that moment (after the step's locks), so they never disagree."""
        return f"({made} > clock_timestamp() - make_interval(secs => {float(self.cfg.ticket_s)}))"

    @staticmethod
    def lock_realm(c, realm, share=False):
        """The realm's row, locked (the first lock of every step that takes several). None if it never said hello."""
        return c.execute(f"SELECT id FROM realms WHERE id = %s FOR {'SHARE' if share else 'UPDATE'}",
                         (realm,)).fetchone()

    @staticmethod
    def realm_now(c, body, share=False):
        """A realm's call: its row locked first, and the caller the realm's process of its last hello.
        realm_unknown when the realm never said hello (or not since a copy was brought back); realm_replaced when
        another process of it has said hello since (or the call names none). share None: only looked at, nothing locked."""
        lock = {False: "FOR UPDATE", True: "FOR SHARE", None: ""}[share]
        row = c.execute(f"SELECT instance FROM realms WHERE id = %s {lock}", (body["realm"],)).fetchone()
        if row is None or not row[0]:
            raise Refused("realm_unknown")
        if body.get("instance") != row[0]:
            raise Refused("realm_replaced")

    # ------------------------------------------------------------------------------------------- the game's calls
    def login(self, body, address):
        if body.get("kind") != "test":
            raise Refused("login_refused")
        if not self.cfg.test_logins:
            raise Refused("test_logins_off")
        name, key = body.get("name"), body.get("key")
        if (address != LOOPBACK or not isinstance(name, str) or not TEST_LOGIN_NAME.match(name) or
                not isinstance(key, str) or not hmac.compare_digest(key.encode(), self.test_key.encode())):
            raise Refused("login_refused")
        with self.db() as c:
            account = c.execute(
                "INSERT INTO accounts (kind, login) VALUES ('test', %s) ON CONFLICT (kind, login) DO UPDATE "
                "SET login = EXCLUDED.login RETURNING id", (name,)).fetchone()[0]
            return auth.session(c, account)

    def logout(self, body, address):
        with self.db() as c:
            if isinstance(body.get("session"), str):
                c.execute("DELETE FROM sessions WHERE token = %s", (body["session"],))

    def game_status(self):
        return self.odycer.game_status() if self.odycer else {}

    def realms(self, body, address):
        with self.db() as c:
            account = self.account_of(c, body)
            rows = c.execute(
                f"SELECT r.id, r.name, {self.up()} AS up, r.lim, "
                "(SELECT count(*) FROM heroes h WHERE h.online_realm = r.id), "
                "(SELECT count(*) FROM heroes h WHERE h.realm = r.id AND h.account = %s) "
                "FROM realms r ORDER BY r.id", (account,)).fetchall()
        return {**self.game_status(), "realms": [{"id": i, "name": n, "up": u, "players": p if u else 0, "limit": lim, "my_heroes": m}
                           for i, n, u, lim, p, m in rows]}

    def heroes(self, body, address):
        with self.db() as c:
            account = self.account_of(c, body)
            realm = self.realm_of(c, body)
            rows = c.execute(
                f"SELECT h.id, h.name, h.identity, h.level, h.place, h.last_played, "
                f"(h.online_realm IS NOT NULL AND {self.up()}) FROM heroes h JOIN realms r ON r.id = h.realm "
                "WHERE h.account = %s AND h.realm = %s ORDER BY h.last_played DESC NULLS LAST, h.id",
                (account, realm)).fetchall()
        return {**self.game_status(), "heroes": [self.listed(*row) for row in rows], "most": self.cfg.most}

    @staticmethod
    def listed(hero, name, identity, level, place, last_played, online):
        return {"id": hero, "name": name, "race": identity["race"], "sex": identity["sex"],
                "class": identity["class"], "level": level, "place": place, "online": bool(online),
                "last_played": last_played.astimezone(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
                if last_played else None}

    def name_free(self, c, realm, raw):
        drawn, key, why = names.check(raw)
        if why:
            raise Refused(why)
        if (c.execute("SELECT 1 FROM heroes WHERE realm = %s AND name_key = %s", (realm, key)).fetchone() or
                c.execute("SELECT 1 FROM realm_ai_names WHERE realm = %s AND name_key = %s",
                          (realm, key)).fetchone()):
            raise Refused("name_taken")
        return drawn, key

    def name(self, body, address):
        with self.db() as c:
            self.account_of(c, body)
            realm = self.realm_of(c, body)
            self.name_free(c, realm, body.get("name"))
        return {"free": True}

    def create(self, body, address):
        with self.db() as c, c.transaction():
            # Password reset locks the account before deleting its sessions. Keep that order here too.
            token = body.get("session")
            if isinstance(token, str):
                c.execute("SELECT id FROM accounts WHERE id=(SELECT account FROM sessions WHERE token=%s) "
                          "FOR UPDATE", (token,))
            account = self.account_of(c, body)
            realm = self.realm_of(c, body)
            # The realm's row first: a realm's hello (which writes its AI players' names) waits for this step, and
            # this step for a hello, so a player's hero and an AI player never take one name unseen.
            self.lock_realm(c, realm, share=True)
            drawn, key = self.name_free(c, realm, body.get("name"))
            identity = self.identity(body.get("identity"))
            have = c.execute("SELECT count(*) FROM heroes WHERE account = %s AND realm = %s",
                             (account, realm)).fetchone()[0]
            if have >= self.cfg.most:
                raise Refused("too_many_heroes")
            row = c.execute(
                "INSERT INTO heroes (account, realm, name, name_key, identity) VALUES (%s, %s, %s, %s, %s) "
                "ON CONFLICT (realm, name_key) DO NOTHING RETURNING id, name, identity, level, place, last_played",
                (account, realm, drawn, key, Jsonb(identity))).fetchone()
            if row is None:
                raise Refused("name_taken")
        return {"hero": self.listed(*row, False)}

    def enter(self, body, address):
        with self.db() as c, c.transaction():
            account = self.account_of(c, body)
            hero = body.get("hero")
            row = c.execute("SELECT realm FROM heroes WHERE id = %s AND account = %s",
                            (hero, account)).fetchone() if type(hero) is int else None
            if row is None:
                raise Refused("hero_unknown")
            realm = row[0]                                        # a hero never changes realm
            self.lock_realm(c, realm)                             # realm, then hero, then tickets
            moderation.check_entry(c, realm, account, hero)
            online, visit = c.execute("SELECT online_realm, visit FROM heroes WHERE id = %s FOR UPDATE", (hero,)).fetchone()
            lim, address_of, up = c.execute(f"SELECT r.lim, r.address, {self.up()} FROM realms r WHERE r.id = %s",
                                            (realm,)).fetchone()
            if not up:
                raise Refused("realm_down")
            if online is not None:
                # He is in a realm's world. The realm learns of it at its next beat, and lets his old connection go if
                # that has fallen silent (a lost line, a game that ended badly). The player asks again.
                with self.back_lock:
                    self.back[hero] = (visit, time.monotonic())
                raise Refused("hero_online")
            busy = c.execute(
                "SELECT (SELECT count(*) FROM heroes WHERE online_realm = %s) + (SELECT count(*) FROM tickets "
                f"WHERE realm = %s AND used IS NULL AND hero <> %s AND {self.fresh_sql()})",
                (realm, realm, hero)).fetchone()[0]
            if busy >= lim:
                raise Refused("realm_full")
            c.execute("DELETE FROM tickets WHERE hero = %s AND used IS NULL", (hero,))
            ticket = secrets.token_urlsafe(24)
            c.execute("INSERT INTO tickets (token, hero, account, realm, made) VALUES (%s, %s, %s, %s, clock_timestamp())",
                      (ticket, hero, account, realm))
        return {"ticket": ticket, "address": address_of, "line": line_name(ticket), "line_key": line_key(ticket)}

    # ------------------------------------------------------------------------------------------- a realm's calls
    def realm_hello(self, body, address):
        realm = body["realm"]
        name, addr, lim, build, ai, instance = (body.get(k) for k in ("name", "address", "limit", "build", "ai_names",
                                                                       "instance"))
        if (not isinstance(instance, str) or not INSTANCE.match(instance) or
                not isinstance(name, str) or not 0 < len(name) <= 64 or not isinstance(addr, str) or
                not 0 < len(addr) <= 128 or type(lim) is not int or not 0 < lim <= self.cfg.limit or
                not isinstance(build, str) or len(build) > 64 or not isinstance(ai, list) or len(ai) > 2000 or
                not all(isinstance(n, str) and 0 < len(n) <= 64 for n in ai)):
            raise Refused("realm_refused")
        with self.db() as c, c.transaction():
            # The realm's row is made first and then locked, so two first hellos at once take turns here.
            c.execute("INSERT INTO realms (id, name, address, lim, build, hello_at, last_beat) VALUES "
                      "(%s, %s, %s, %s, %s, clock_timestamp(), clock_timestamp()) ON CONFLICT (id) DO NOTHING",
                      (realm, name, addr, lim, build))
            current = c.execute("SELECT instance FROM realms WHERE id = %s FOR UPDATE", (realm,)).fetchone()[0]
            again = current == instance
            if not again and c.execute("SELECT 1 FROM realm_instances WHERE realm = %s AND instance = %s",
                                       (realm, instance)).fetchone():
                raise Refused("realm_replaced")                   # a late hello of a process already replaced
            started = INSTANCE.match(current)
            if not again and started and int(started.group(1)) > int(INSTANCE.match(instance).group(1)):
                raise Refused("realm_replaced")                   # a late first hello of a process before this one
            if not again:
                # A previous process can no longer replay a request once its instance is retired.
                c.execute("DELETE FROM realm_receipts WHERE realm = %s", (realm,))
                # A new process of the realm: none of its heroes is in its world, its unused tickets end, the process
                # it replaces is retired (its calls, and its hello, are refused from now on), and its visit numbers
                # go on from the clock.
                if current:
                    c.execute("INSERT INTO realm_instances (realm, instance) VALUES (%s, %s) ON CONFLICT DO NOTHING",
                              (realm, current))
                c.execute("UPDATE heroes SET online_realm = NULL, online_since = NULL WHERE online_realm = %s",
                          (realm,))
                c.execute("DELETE FROM tickets WHERE realm = %s AND used IS NULL", (realm,))
            visits = c.execute(
                "UPDATE realms SET name = %s, address = %s, lim = %s, build = %s, hello_at = clock_timestamp(), "
                f"last_beat = clock_timestamp(), instance = %s, visits = CASE WHEN %s THEN visits ELSE "
                f"greatest(visits, {VISITS_FROM_CLOCK}) END WHERE id = %s RETURNING visits",
                (name, addr, lim, build, instance, again, realm)).fetchone()[0]
            c.execute("DELETE FROM realm_ai_names WHERE realm = %s", (realm,))
            keyed = {names.key(n): n for n in ai}
            if keyed:
                c.cursor().executemany("INSERT INTO realm_ai_names (realm, name_key, name) VALUES (%s, %s, %s)",
                              [(realm, k, n) for k, n in keyed.items()])
            clash = [r[0] for r in c.execute(
                "SELECT a.name FROM realm_ai_names a JOIN heroes h ON h.realm = a.realm AND h.name_key = a.name_key "
                "WHERE a.realm = %s ORDER BY a.name", (realm,)).fetchall()]
        return {"clash": clash, "again": again, "visits": visits}

    def realm_beat(self, body, address):
        heroes, upto = body.get("heroes"), body.get("upto")
        if (not isinstance(heroes, list) or not all(type(h) is int for h in heroes) or type(upto) is not int or
                upto < 0):
            raise Refused("bad_request")
        realm = body["realm"]
        with self.db() as c, c.transaction():
            self.realm_now(c, body)                                # realm, then heroes, then tickets
            c.execute("UPDATE realms SET last_beat = clock_timestamp() WHERE id = %s", (realm,))
            # A hero the realm no longer has is free again, but not one let in less than a beat ago, and only one
            # whose visit the beat covers: a beat sent before a hero's admission frees nobody let in after it, however
            # late it comes. Nothing frees a hero by time alone while his realm's process lives (the realm asks again
            # for an answer it lacks, so its upto comes to cover every visit).
            c.execute("UPDATE heroes SET online_realm = NULL, online_since = NULL WHERE online_realm = %s "
                      "AND NOT (id = ANY(%s)) AND online_since < clock_timestamp() - make_interval(secs => %s) "
                      "AND visit <= %s", (realm, heroes, float(self.cfg.grace_s), upto))
            # Old tickets go, but never the one of a visit that lasts (the realm may still ask for it again).
            c.execute("DELETE FROM tickets t WHERE t.realm = %s AND t.made < now() - interval '1 day' AND NOT EXISTS "
                      "(SELECT 1 FROM heroes h WHERE h.id = t.hero AND h.online_realm = t.realm AND h.visit = t.visit)",
                      (realm,))
            banned = [{"hero": h, "visit": v, "banned": True} for h,v in c.execute(
                f"SELECT h.id,h.visit FROM heroes h WHERE h.online_realm=%s AND EXISTS ("
                f"SELECT 1 FROM realm_discipline d WHERE d.realm=h.realm AND d.account=h.account "
                f"AND (d.hero IS NULL OR d.hero=h.id) AND {moderation.ACTIVE})", (realm,))]
        with self.back_lock:
            now = time.monotonic()
            self.back = {h: one for h, one in self.back.items() if now - one[1] <= 3 * self.cfg.grace_s}
            return {"back": banned + [{"hero": h, "visit": self.back[h][0]} for h in heroes if h in self.back]}

    def realm_line(self, body, address):
        """The key of a line: a game stands at the realm's door and says the line's name, never yet its ticket. Nothing is used
        up and nothing is locked; the rules are the ticket's own, so one that will be refused hears it before the line is there.
        Only the last ten minutes' tickets are looked through (an older one is unknown): names that nobody was given cost little."""
        name = body.get("line")
        if not isinstance(name, str) or not LINE_NAME.match(name):
            raise Refused("ticket_unknown")
        with self.db() as c, c.transaction():
            self.realm_now(c, body, share=None)
            row = c.execute(f"SELECT token, realm, used IS NOT NULL, NOT {self.fresh_sql()} FROM tickets WHERE "
                            "made > now() - interval '10 minutes' AND substr(encode(sha256(convert_to('line:' || token, 'UTF8')), 'hex'), 1, 32) = %s", (name,)).fetchone()
        if row is None:
            raise Refused("ticket_unknown")
        ticket, realm, used, old = row
        if realm != body["realm"]:
            raise Refused("wrong_realm")
        if used or old:
            raise Refused("ticket_used" if used else "ticket_old")
        return {"line_key": line_key(ticket)}

    def realm_ticket(self, body, address):
        ticket = body.get("ticket")
        if not isinstance(ticket, str):
            raise Refused("ticket_unknown")
        with self.db() as c, c.transaction():
            self.realm_now(c, body)                                # realm, then hero, then the ticket
            row = c.execute("SELECT hero, realm FROM tickets WHERE token = %s", (ticket,)).fetchone()
            if row is None:
                raise Refused("ticket_unknown")
            hero, realm = row
            if realm != body["realm"]:
                raise Refused("wrong_realm")
            online, current = c.execute("SELECT online_realm, visit FROM heroes WHERE id = %s FOR UPDATE",
                                        (hero,)).fetchone()
            row = c.execute(f"SELECT account, used IS NOT NULL, NOT {self.fresh_sql()}, visit FROM tickets "
                            "WHERE token = %s FOR UPDATE", (ticket,)).fetchone()
            if row is None:                                               # replaced by a new entry meanwhile
                raise Refused("ticket_unknown")
            account, used, old, made = row
            moderation.check_entry(c, realm, account, hero)
            grade = staff.grade(c, realm, account)
            if used:
                # The same process asks again for the ticket it took (its answer was lost), and the hero is still in
                # that visit: the same admission again, with the record as it is now. Anything else: ticket_used.
                if made is not None and online == realm and current == made:
                    h = c.execute("SELECT id, name, identity, version, sections, level, place FROM heroes "
                                  "WHERE id = %s", (hero,)).fetchone()
                    return dict(self.admitted(account, h, made, again=True), grade=grade)
                raise Refused("ticket_used")
            if old:
                raise Refused("ticket_old")
            if not grade:
                firewall.check(c, body, realm, hero)
            visit = c.execute("UPDATE realms SET visits = visits + 1 WHERE id = %s RETURNING visits",
                              (realm,)).fetchone()[0]
            c.execute("UPDATE tickets SET used = clock_timestamp(), visit = %s WHERE token = %s", (visit, ticket))
            # Each admission is a new visit, and moves the record's version on by one: a save or leave of an earlier
            # visit carries another visit (not_here), so it can never overwrite this visit or let it go.
            h = c.execute("UPDATE heroes SET online_realm = %s, online_since = clock_timestamp(), "
                          "last_played = clock_timestamp(), version = version + 1, visit = %s "
                          "WHERE id = %s RETURNING id, name, identity, version, sections, level, place",
                          (realm, visit, hero)).fetchone()
        return dict(self.admitted(account, h, visit), grade=grade)

    @staticmethod
    def admitted(account, h, visit, again=False):
        return {"account": account, "visit": visit, "again": again,
                "hero": {"id": h[0], "name": h[1], "identity": h[2]},
                "record": {"version": h[3], "sections": h[4], "level": h[5], "place": h[6]}}

    def realm_save(self, body, address, leave=False):
        with self.db() as c, c.transaction():
            self.realm_now(c, body, share=True)
            return self._write_record(c, body, leave)

    @staticmethod
    def _write_record(c, body, leave=False):
        hero, version, sections, level, place, visit = (body.get(k) for k in ("hero", "version", "sections", "level",
                                                                                  "place", "visit"))
        if (type(hero) is not int or type(version) is not int or type(visit) is not int or
                not isinstance(sections, dict) or
                len(sections) > 32 or not all(SECTION_NAME.match(k) for k in sections) or
                type(level) is not int or not 0 < level <= 1000 or not isinstance(place, str) or len(place) > 128):
            raise Refused("bad_request")
        realm = body["realm"]
        then = ", online_realm = NULL, online_since = NULL" if leave else ""
        row = c.execute(
            f"UPDATE heroes SET sections = %s, level = %s, place = %s, version = version + 1, "
            f"last_played = now(){then} WHERE id = %s AND online_realm = %s AND visit = %s AND version = %s "
            "RETURNING version", (Jsonb(sections), level, place, hero, realm, visit, version)).fetchone()
        now = None if row else c.execute("SELECT online_realm, visit, version FROM heroes WHERE id = %s",
                                         (hero,)).fetchone()
        if row is not None:
            return {"version": row[0]}
        if now is None:
            raise Refused("hero_unknown")
        if now[0] != realm or now[1] != visit:
            # Not in this realm's world, or not on this visit: a late call of an earlier visit changes nothing and
            # learns nothing of the new one.
            raise Refused("not_here")
        # The version the service has, for this very visit: a realm whose last answer was lost sees whether its save
        # went in.
        raise Refused("version_old", version=now[2])

    def realm_moderation(self, body, address, *, connection):
        return moderation.manage(connection, body)

    def realm_operation(self, route, path, body, address):
        """One commit per operation, including the answer to a retry after a broken connection."""
        op = body.get("operation")
        if not isinstance(op, str) or not re.fullmatch("[0-9a-f]{32}", op):
            raise Refused("bad_request")
        data = {k: v for k, v in body.items() if k not in ("ask", "key")}
        fingerprint = hashlib.sha256(json.dumps([path, data], sort_keys=True).encode()).hexdigest()
        key = (body["realm"], body["instance"], op)
        with self.db() as c, c.transaction():
            self.realm_now(c, body, share=path != "/realm/moderation")
            # Concurrent retries wait here. A rollback leaves no receipt and neither hero is saved.
            if not c.execute(
                    "INSERT INTO realm_receipts VALUES (%s,%s,%s,%s,'{}') "
                    "ON CONFLICT DO NOTHING RETURNING operation", (*key, fingerprint)).fetchone():
                previous, reply = c.execute(
                    "SELECT fingerprint, reply FROM realm_receipts WHERE realm=%s AND instance=%s AND operation=%s",
                    key).fetchone()
                if previous != fingerprint:
                    raise Refused("bad_request")
                return reply
            reply = route(body, address, connection=c)
            c.execute("UPDATE realm_receipts SET reply=%s WHERE realm=%s AND instance=%s AND operation=%s",
                      (Jsonb(reply), *key))
            return reply

    def realm_trade(self, body, address, *, connection):
        records = body.get("records")
        if (not isinstance(records, list) or len(records) != 2 or
                not all(isinstance(r, dict) and type(r.get("hero")) is int and r["hero"] > 0 for r in records)
                or records[0]["hero"] == records[1]["hero"]):
            raise Refused("bad_request")
        versions = {}
        for record in sorted(records, key=lambda r: r["hero"]):
            result = self._write_record(connection, dict(record, realm=body["realm"]))
            versions[record["hero"]] = result["version"]
        return {"operation": body["operation"], "versions": [versions[r["hero"]] for r in records]}

    def realm_leave(self, body, address):
        return self.realm_save(body, address, leave=True)

    # ------------------------------------------------------------------------------------------- persistent guilds (M7)
    def _guild_payload(self, c, guild_id):
        g = c.execute("SELECT id, name, leader_hero FROM guilds WHERE id = %s", (guild_id,)).fetchone()
        if g is None:
            return None
        rows = c.execute(
            "SELECT m.hero, h.name, h.level, m.rank, (h.online_realm IS NOT NULL) "
            "FROM guild_members m JOIN heroes h ON h.id = m.hero "
            "WHERE m.guild = %s "
            "ORDER BY CASE m.rank WHEN 'leader' THEN 0 WHEN 'officer' THEN 1 ELSE 2 END, m.joined, m.hero",
            (guild_id,),
        ).fetchall()
        return {
            "id": g[0],
            "name": g[1],
            "leader": g[2],
            "members": [
                {"hero": r[0], "name": r[1], "level": r[2], "rank": r[3], "online": bool(r[4])}
                for r in rows
            ],
        }

    def _clean_guild_name(self, raw):
        if not isinstance(raw, str):
            raise Refused("bad_request")
        clean = " ".join(raw.strip().split())
        if len(clean) < 3 or len(clean) > 32 or any(ord(ch) < 32 for ch in clean):
            raise Refused("guild_name_invalid")
        key = names.key(clean)
        if not key:
            raise Refused("guild_name_invalid")
        return clean, key

    @contextlib.contextmanager
    def _guild_connection(self, body, connection):
        if connection is not None:
            yield connection
        else:
            with self.db() as c, c.transaction():
                self.realm_now(c, body, share=True)
                yield c

    def realm_guild_create(self, body, address, *, connection=None):
        hero = body.get("hero")
        if type(hero) is not int or hero <= 0:
            raise Refused("bad_request")
        name, key = self._clean_guild_name(body.get("name"))
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            h = c.execute("SELECT realm FROM heroes WHERE id = %s FOR UPDATE", (hero,)).fetchone()
            if h is None or h[0] != realm:
                raise Refused("hero_unknown")
            if c.execute("SELECT 1 FROM guild_members WHERE hero = %s", (hero,)).fetchone():
                raise Refused("already_in_guild")
            if c.execute("SELECT 1 FROM guilds WHERE realm = %s AND name_key = %s", (realm, key)).fetchone():
                raise Refused("guild_name_taken")
            gid = c.execute(
                "INSERT INTO guilds (realm, name, name_key, leader_hero) VALUES (%s, %s, %s, %s) RETURNING id",
                (realm, name, key, hero),
            ).fetchone()[0]
            c.execute("INSERT INTO guild_members (guild, hero, rank) VALUES (%s, %s, 'leader')", (gid, hero))
            c.execute(
                "UPDATE heroes SET identity = jsonb_set(identity, '{guild}', to_jsonb(%s::text), true) WHERE id = %s",
                (name, hero),
            )
            return {"guild": self._guild_payload(c, gid)}

    def realm_guild_join(self, body, address, *, connection=None):
        guild_id, hero = body.get("guild"), body.get("hero")
        member_limit = body.get("member_limit", 50)
        if type(member_limit) is not int or not 1 <= member_limit <= 50:
            raise Refused("bad_request")
        if type(guild_id) is not int or guild_id <= 0 or type(hero) is not int or hero <= 0:
            raise Refused("bad_request")
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            g = c.execute("SELECT name FROM guilds WHERE id = %s AND realm = %s FOR UPDATE", (guild_id, realm)).fetchone()
            if g is None:
                raise Refused("guild_unknown")
            h = c.execute("SELECT realm FROM heroes WHERE id = %s FOR UPDATE", (hero,)).fetchone()
            if h is None or h[0] != realm:
                raise Refused("hero_unknown")
            if c.execute("SELECT 1 FROM guild_members WHERE hero = %s", (hero,)).fetchone():
                raise Refused("already_in_guild")
            if c.execute("SELECT count(*) FROM guild_members WHERE guild=%s", (guild_id,)).fetchone()[0] >= member_limit:
                raise Refused("guild_full")
            c.execute("INSERT INTO guild_members (guild, hero, rank) VALUES (%s, %s, 'member')", (guild_id, hero))
            c.execute(
                "UPDATE heroes SET identity = jsonb_set(identity, '{guild}', to_jsonb(%s::text), true) WHERE id = %s",
                (g[0], hero),
            )
            return {"guild": self._guild_payload(c, guild_id)}

    def realm_guild_leave(self, body, address, *, connection=None):
        hero = body.get("hero")
        if type(hero) is not int or hero <= 0:
            raise Refused("bad_request")
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            m = c.execute(
                "SELECT m.guild, m.rank FROM guild_members m JOIN guilds g ON g.id = m.guild "
                "WHERE m.hero = %s AND g.realm = %s FOR UPDATE",
                (hero, realm),
            ).fetchone()
            if m is None:
                raise Refused("not_in_guild")
            guild_id, rank = m
            c.execute("DELETE FROM guild_members WHERE hero = %s", (hero,))
            c.execute(
                "UPDATE heroes SET identity = jsonb_set(identity, '{guild}', '\"\"'::jsonb, true) WHERE id = %s",
                (hero,),
            )
            remaining = c.execute(
                "SELECT hero FROM guild_members WHERE guild = %s "
                "ORDER BY CASE rank WHEN 'leader' THEN 0 WHEN 'officer' THEN 1 ELSE 2 END, joined, hero LIMIT 1",
                (guild_id,),
            ).fetchone()
            if remaining is None:
                c.execute("DELETE FROM guilds WHERE id = %s", (guild_id,))
                return {"disbanded": True, "new_leader": None, "guild": None}
            new_leader = None
            if rank == "leader":
                new_leader = remaining[0]
                c.execute("UPDATE guild_members SET rank = 'leader' WHERE hero = %s", (new_leader,))
                c.execute("UPDATE guilds SET leader_hero = %s WHERE id = %s", (new_leader, guild_id))
            return {"disbanded": False, "new_leader": new_leader, "guild": self._guild_payload(c, guild_id)}

    def realm_guild_kick(self, body, address, *, connection=None):
        actor, target = body.get("actor"), body.get("target")
        if type(actor) is not int or actor <= 0 or type(target) is not int or target <= 0 or actor == target:
            raise Refused("bad_request")
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            a = c.execute(
                "SELECT m.guild, m.rank FROM guild_members m JOIN guilds g ON g.id = m.guild "
                "WHERE m.hero = %s AND g.realm = %s FOR UPDATE",
                (actor, realm),
            ).fetchone()
            if a is None:
                raise Refused("not_in_guild")
            guild_id, actor_rank = a
            if actor_rank not in ("leader", "officer"):
                raise Refused("no_permission")
            t = c.execute("SELECT rank FROM guild_members WHERE guild = %s AND hero = %s FOR UPDATE", (guild_id, target)).fetchone()
            if t is None:
                raise Refused("not_in_guild")
            target_rank = t[0]
            if target_rank == "leader" or (actor_rank == "officer" and target_rank == "officer"):
                raise Refused("no_permission")
            c.execute("DELETE FROM guild_members WHERE hero = %s", (target,))
            c.execute(
                "UPDATE heroes SET identity = jsonb_set(identity, '{guild}', '\"\"'::jsonb, true) WHERE id = %s",
                (target,),
            )
            return {"guild": self._guild_payload(c, guild_id)}

    def realm_guild_rank(self, body, address, *, connection=None):
        actor, target, rank = body.get("actor"), body.get("target"), body.get("rank")
        if (type(actor) is not int or actor <= 0 or type(target) is not int or target <= 0 or actor == target
                or rank not in ("leader", "officer", "member")):
            raise Refused("bad_request")
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            a = c.execute(
                "SELECT m.guild, m.rank FROM guild_members m JOIN guilds g ON g.id = m.guild "
                "WHERE m.hero = %s AND g.realm = %s FOR UPDATE",
                (actor, realm),
            ).fetchone()
            if a is None:
                raise Refused("not_in_guild")
            guild_id, actor_rank = a
            if actor_rank != "leader":
                raise Refused("no_permission")
            t = c.execute("SELECT rank FROM guild_members WHERE guild = %s AND hero = %s FOR UPDATE", (guild_id, target)).fetchone()
            if t is None:
                raise Refused("not_in_guild")
            if rank == "leader":
                c.execute("UPDATE guild_members SET rank = 'officer' WHERE hero = %s", (actor,))
                c.execute("UPDATE guild_members SET rank = 'leader' WHERE hero = %s", (target,))
                c.execute("UPDATE guilds SET leader_hero = %s WHERE id = %s", (target, guild_id))
            else:
                c.execute("UPDATE guild_members SET rank = %s WHERE hero = %s", (rank, target))
            return {"guild": self._guild_payload(c, guild_id)}

    def realm_guild_info(self, body, address, *, connection=None):
        hero, guild_id = body.get("hero"), body.get("guild")
        if hero is None and guild_id is None:
            raise Refused("bad_request")
        realm = body["realm"]
        with self._guild_connection(body, connection) as c:
            if guild_id is None:
                if type(hero) is not int or hero <= 0:
                    raise Refused("bad_request")
                row = c.execute(
                    "SELECT m.guild FROM guild_members m JOIN guilds g ON g.id = m.guild WHERE m.hero = %s AND g.realm = %s",
                    (hero, realm),
                ).fetchone()
                if row is None:
                    former = c.execute("SELECT identity->>'guild' FROM heroes WHERE id = %s AND realm = %s", (hero, realm)).fetchone()
                    return {"guild": None, "former_member": bool(former and former[0] == "")}
                guild_id = row[0]
            else:
                if type(guild_id) is not int or guild_id <= 0:
                    raise Refused("bad_request")
                if not c.execute("SELECT 1 FROM guilds WHERE id = %s AND realm = %s", (guild_id, realm)).fetchone():
                    return {"guild": None}
            return {"guild": self._guild_payload(c, guild_id)}


# ----------------------------------------------------------------------------------------------- HTTP
class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "bs-accounts"
    sys_version = ""

    def log_message(self, fmt, *args):
        pass

    def answer(self, status, out, body=True):
        data = json.dumps(out, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        if body:
            self.wfile.write(data)

    def refuse_other(self):
        self.close_connection = True
        self.answer(200, {"ok": False, "ask": None, "why": "bad_request"}, body=self.command != "HEAD")
        logging.info("%s bad_request None", self.route())

    do_GET = do_PUT = do_DELETE = do_PATCH = do_OPTIONS = do_HEAD = do_TRACE = do_CONNECT = refuse_other

    def method(self):
        """The request's method, also when the HTTP layer refused its line before it set one (the line's first word)."""
        command = getattr(self, "command", None)
        if command:
            return command
        raw = getattr(self, "raw_requestline", b"") or b""
        return raw.split(None, 1)[0].decode("latin-1").upper() if raw.split(None, 1) else ""

    def send_error(self, code, message=None, explain=None):
        """Any request the HTTP layer itself refuses (an unknown method, a bad request line): the same JSON refusal,
        with no body for a HEAD."""
        self.close_connection = True
        if getattr(self, "request_version", "HTTP/0.9") == "HTTP/0.9":
            self.request_version = "HTTP/1.1"                     # refused at its line: still a status line and headers
        try:
            self.answer(200, {"ok": False, "ask": None, "why": "bad_request"}, body=self.method() != "HEAD")
        except OSError:
            pass

    def route(self):
        """The call's name for the log: a known route, else "unknown". A path's query or anything else is never logged."""
        return self.path if self.path in ROUTE_NAMES else "unknown"

    def do_POST(self):
        app = self.server.app
        start = time.monotonic()
        ask, status, out = None, 200, None
        try:
            size = int(self.headers.get("Content-Length", "-1"))
        except ValueError:
            size = -1
        if (size < 0 or size > app.cfg.max_body or len(self.headers.get_all("Content-Length", [])) != 1
                or "Transfer-Encoding" in self.headers):
            self.close_connection = True
            out = {"ok": False, "ask": None, "why": "bad_request"}
        else:
            raw = self.rfile.read(size)
            try:
                body = json.loads(raw.decode("utf-8"))
            except (UnicodeDecodeError, ValueError, RecursionError):
                body = None
            if not isinstance(body, dict) or type(body.get("ask")) is not int:
                out = {"ok": False, "ask": None, "why": "bad_request"}
            else:
                ask = body["ask"]
                try:
                    address = self.client_address[0]
                    if self.server.players:
                        supplied = self.headers.get_all("X-Real-IP", [])
                        try:
                            if address != LOOPBACK or len(supplied) != 1 or "%" in supplied[0]:
                                raise ValueError
                            peer = ipaddress.ip_address(supplied[0])
                            address = str(getattr(peer, "ipv4_mapped", None) or peer)
                        except ValueError:
                            raise Refused("bad_request") from None
                    out = {"ok": True, "ask": ask, **app.handle(self.path, body, address,
                                                                players=self.server.players)}
                except Refused as r:
                    out = {"ok": False, "ask": ask, "why": r.why, **r.more}
                except psycopg.OperationalError as e:
                    status, out = 503, {"ok": False, "ask": ask, "why": "unavailable"}
                    logging.warning("%s: the database: %s", self.route(), type(e).__name__)
                except Exception as e:
                    # Only the error's class: its text may hold a value of the call (a database error's detail can
                    # name a key or a token).
                    logging.error("%s failed: %s", self.route(), type(e).__name__)
                    status, out = 500, {"ok": False, "ask": ask, "why": "unavailable"}
        self.answer(status, out)
        logging.info("%s %s %.1f ms", self.route(), "ok" if out.get("ok") else out.get("why"),
                     (time.monotonic() - start) * 1000)


class Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = system.REUSE_ADDRESS
    players = False

    def __init__(self, server_address, RequestHandlerClass):
        self._executor = concurrent.futures.ThreadPoolExecutor(
            max_workers=limits.HTTP_WORKERS, thread_name_prefix="accounts-http"
        )
        super().__init__(server_address, RequestHandlerClass)

    def process_request(self, request, client_address):
        self._executor.submit(self.process_request_thread, request, client_address)

    def server_close(self):
        super().server_close()
        self._executor.shutdown(wait=False)

    def handle_error(self, request, client_address):
        logging.warning("HTTP request interrupted")

    def get_request(self):
        sock, addr = super().get_request()
        sock.settimeout(30)
        return sock, addr

    def server_bind(self):
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def arguments(argv=None):
    p = argparse.ArgumentParser(prog="accounts.service")
    p.add_argument("--home", required=True)
    p.add_argument("--port", type=int, default=7700)
    p.add_argument("--players-port", type=int, help="additional loopback port for the HTTPS proxy only")
    p.add_argument("--db-port", type=int, default=7701)
    p.add_argument("--test-logins", action="store_true", help="the test login works (never in a public build)")
    p.add_argument("--ticket-seconds", type=float, default=30)
    p.add_argument("--down-seconds", type=float, default=15, help="a realm with no beat for so long is down")
    p.add_argument("--beat-seconds", type=float, default=5, help="a realm's beat; a hero just let in waits one")
    p.add_argument("--most", type=int, default=8, help="heroes an account may have on a realm")
    p.add_argument("--limit", type=int, default=100, help="the most players a realm may have")
    p.add_argument("--calls-a-second", type=int, default=limits.SESSION_CALLS_PER_SECOND)
    p.add_argument("--max-body", type=int, default=8 << 20)
    p.add_argument("--ready-file", help="written with this process's pid and port once the port is bound")
    p.add_argument("--home-checked", action="store_true",
                   help="the starter audited the home under its lock just now (run.py start); not again here")
    return p.parse_args(argv)


def main(argv=None):
    os.umask(0o077)
    cfg = Config(arguments(argv))
    if cfg.home.restore_unfinished():
        raise SystemExit("a restore of this home began and did not end: run `run.py restore` again first")
    if cfg.home_checked:
        cfg.home.secure()
        cfg.home._secured = True                                  # audited by the starter under the home's lock
    os.makedirs(cfg.home.logs, exist_ok=True)
    log = logging.handlers.RotatingFileHandler(os.path.join(cfg.home.logs, "service.log"),
                                              maxBytes=4 << 20, backupCount=3, encoding="utf-8")
    logging.basicConfig(handlers=[log], level=logging.INFO,
                        format="%(asctime)s %(levelname)s %(message)s")
    app = App(cfg)
    server = Server((LOOPBACK, cfg.port), Handler)
    server.app = app
    players = None
    if cfg.players_port is not None:
        players = Server((LOOPBACK, cfg.players_port), Handler)
        players.app, players.players = app, True
        threading.Thread(target=players.serve_forever, daemon=True).start()
        logging.info("players port %d, mail mode %s", cfg.players_port, app.accounts.mailer.mode)
    if cfg.ready_file:
        # The port is this process's now (bound with SO_EXCLUSIVEADDRUSE): the starter waits for this very process.
        # The venv's python.exe starts the interpreter as its child, so the starter knows the parent's pid.
        part = cfg.ready_file + ".part"
        with open(part, "w", encoding="utf-8") as f:
            json.dump({"pid": os.getpid(), "created": own_created(), "parent": os.getppid(),
                       "parent_created": created_of(os.getppid()), "port": cfg.port,
                       "home": os.path.normcase(cfg.home.path)}, f)
        os.replace(part, cfg.ready_file)
    logging.info("local port %d (test logins %s, realms 1 to %d)", cfg.port,
                 "on" if cfg.test_logins else "off", REALMS)
    try:
        server.serve_forever()
    finally:
        server.server_close()
        if players:
            players.shutdown()
            players.server_close()
        if app.gateway:
            app.gateway.close()


if __name__ == "__main__":
    sys.exit(main())
