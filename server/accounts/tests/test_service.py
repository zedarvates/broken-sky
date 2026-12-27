"""What the service proves by itself (server/README.md, the nine points), with no game.

The tests make their own home (server/accounts/local/test) with its own database and keys, on five test ports from
BS_ACCOUNTS_TEST_PORT (default 7835): the database there, the service one above, a second
service with test logins off two above, and the realms' addresses (only written, never listened on) above that; all
on the IPv4 loopback. The client
here plays the game's part (a session) and the realm's part (a realm's key). The real times are used: a ticket
lives 30 s, a realm is down after 15 s with no beat, so the run takes a few minutes.
"""
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))

import datetime
import http.client
import json
import os
import random
import secrets
import shutil
import socket
import statistics
import subprocess
import sys
import threading
import time
import unittest

import psycopg

from accounts import copies, mail, pg, proc, service
from .mail_cases import MailCases

HOME = os.path.join(pg.LOCAL, "test")
BASE = int(os.environ.get("BS_ACCOUNTS_TEST_PORT", "7835"))
DB_PORT, PORT, PORT_OFF = BASE, BASE + 1, BASE + 2
RUN_PY = os.path.join(pg.ROOT, "run.py")
EXTRA = ()
TABLES = "realm_receipts, guild_members, guilds, tickets, sessions, realm_ai_names, heroes, realms, accounts, auth_events, account_codes"

home = None
keys = None


def setUpModule():
    global home, keys
    old = pg.Home(HOME, DB_PORT)
    if os.path.exists(HOME):
        proc.stop_service(old)
        old.stop("immediate")
        shutil.rmtree(HOME)
    home = pg.Home(HOME, DB_PORT)
    home.init(log=lambda *a: None)
    keys = home.keys()
    start_service()


def start_service():
    proc.start_service(home, PORT, test_logins=True, extra=EXTRA)


def tearDownModule():
    proc.stop_service(home)
    home.stop()
    if os.environ.get("BS_ACCOUNTS_KEEP") != "1":
        shutil.rmtree(HOME, ignore_errors=True)


def admin(autocommit=True):
    return psycopg.connect(host=LOCAL_IPV4, port=DB_PORT, user=pg.ADMIN, password=keys["db_admin"],
                           dbname=pg.DATABASE, autocommit=autocommit)


def reload_keys():
    """After a restore every realm has a new key (the caller's files too)."""
    global keys
    home._keys = None
    keys = home.keys()


def reset():
    with admin() as c:
        c.execute(f"TRUNCATE {TABLES} RESTART IDENTITY CASCADE")


def record(hero):
    with admin() as c:
        return c.execute("SELECT version, sections, level, place, online_realm FROM heroes WHERE id = %s",
                         (hero,)).fetchone()


SECRET_FIELDS = ("session", "ticket", "key", "test_login_key", "line_key")


class Answer(dict):
    """An answer as a failed test shows it: a session, a ticket or a key is never printed."""

    def __repr__(self):
        return repr({k: ("<hidden>" if k in SECRET_FIELDS else v) for k, v in self.items()})

    __str__ = __repr__


class Client:
    """One player's or one realm's side: every call carries its own number, and the answer must carry it back."""

    def __init__(self, port=PORT):
        self.port = port
        self.n = random.randrange(1, 1 << 30)

    def call(self, path, **body):
        self.n += 1
        body["ask"] = self.n
        status, answer = proc.ask(self.port, path, body, timeout=30)
        answer = Answer(answer)
        assert answer.get("ask") == self.n, (path, answer)
        return answer

    def login(self, name):
        a = self.call("/login", kind="test", name=name, key=keys["test_login_key"])
        assert a["ok"], a
        self.session, self.account = a["session"], a["account"]
        return self

    def create(self, realm, name, race="human", sex="male", cls="cl_knight"):
        return self.call("/heroes/create", session=self.session, realm=realm, name=name,
                         identity={"race": race, "sex": sex, "class": cls, "look": {"hair": 1}})

    def hero(self, realm, name):
        a = self.create(realm, name)
        assert a["ok"], a
        return a["hero"]["id"]

    def enter(self, hero):
        return self.call("/enter", session=self.session, hero=hero)


def new_instance(at=None):
    """A realm process's instance: its start time in milliseconds, a dash and a random part (server/README.md)."""
    return f"{int(time.time() * 1000) if at is None else at}-{secrets.token_hex(8)}"


class Realm(Client):
    """One process of a realm: the instance it named at its hello, the visit of each hero it let in, and its beats'
    upto: the highest visit number up to which it has had every answer (from its hello's `visits` on)."""

    def __init__(self, realm, port=PORT, instance=None, shared=None):
        super().__init__(port)
        self.realm = realm
        self.instance = instance or new_instance()
        self.shared = shared if shared is not None else {"base": 0, "seen": set(), "visits": {}}

    @property
    def visits(self):
        return self.shared["visits"]

    @property
    def upto(self):
        n = self.shared["base"]
        while n + 1 in self.shared["seen"]:
            n += 1
        return n

    def twin(self):
        """Another client of the same process (its own ask numbers; the same instance, visits and upto)."""
        return Realm(self.realm, self.port, self.instance, self.shared)

    def restart(self, **kw):
        """A new process of this realm: a new instance, and its hello."""
        self.instance, self.shared = new_instance(), {"base": 0, "seen": set(), "visits": {}}
        return self.hello(**kw)

    def rcall(self, path, **body):
        body.setdefault("instance", self.instance)
        return self.call(path, realm=self.realm, key=keys["realm_keys"][str(self.realm)], **body)

    def hello(self, limit=32, ai=()):
        a = self.rcall("/realm/hello", name=f"Test realm {self.realm}", address=f"{LOCAL_IPV4}:{PORT_OFF + self.realm}",
                       limit=limit, build="test", ai_names=list(ai))
        assert a["ok"], a
        if not a["again"]:
            self.shared["base"], self.shared["seen"] = a["visits"], set()
        return a

    def beat(self, heroes=(), upto=None):
        return self.rcall("/realm/beat", heroes=list(heroes), upto=self.upto if upto is None else upto)

    def ticket(self, ticket):
        a = self.rcall("/realm/ticket", ticket=ticket)
        if a.get("ok"):
            self.visits[a["hero"]["id"]] = a["visit"]
            self.shared["seen"].add(a["visit"])
        return a

    def save(self, hero, version, sections, level=1, place="yard", visit=None, path="/realm/save"):
        return self.rcall(path, hero=hero, version=version, sections=sections, level=level, place=place,
                          visit=self.visits.get(hero, 0) if visit is None else visit)

    def leave(self, hero, version, sections, level=1, place="yard", visit=None):
        return self.save(hero, version, sections, level, place, visit, path="/realm/leave")

    def join(self, player, hero):
        """The player enters, and this realm takes his ticket: the hero is in its world. Gives the record's version."""
        e = player.enter(hero)
        assert e["ok"], e
        t = self.ticket(e["ticket"])
        assert t["ok"], t
        return t["record"]["version"]


class Case(unittest.TestCase):
    def setUp(self):
        reset()
        self.r1 = Realm(1)
        self.r1.hello()

    def refused(self, answer, why):
        self.assertFalse(answer["ok"], answer)
        self.assertEqual(answer["why"], why, answer)


# ------------------------------------------------------------------------------------------------- the form
class T0TheForm(Case):
    def test_ask_comes_back(self):
        p = Client().login("form")
        for _ in range(3):
            a = p.call("/realms", session=p.session)
            self.assertTrue(a["ok"])

    def test_bad_requests(self):
        p = Client().login("form")
        self.refused(p.call("/no_such_call", session=p.session), "bad_request")
        status, a = proc.ask(PORT, "/realms", {"session": p.session})
        self.assertEqual((a["ok"], a["why"], a["ask"]), (False, "bad_request", None))
        status, a = proc.ask(PORT, "/realms", ["a list"])
        self.assertEqual(a["why"], "bad_request")
        import urllib.request
        req = urllib.request.Request(f"http://{LOCAL_IPV4}:{PORT}/realms", data=b"{not json", method="POST")
        with urllib.request.urlopen(req, timeout=5) as r:
            self.assertIn(b'"bad_request"', r.read())
        with urllib.request.urlopen(f"http://{LOCAL_IPV4}:{PORT}/realms", timeout=5) as r:
            self.assertIn(b'"bad_request"', r.read())

    def test_an_ask_that_is_not_a_whole_number(self):
        p = Client().login("form")
        for ask in ("7", 7.5, True, None, [7]):
            status, a = proc.ask(PORT, "/realms", {"session": p.session, "ask": ask})
            self.assertEqual((a["ok"], a["why"], a["ask"]), (False, "bad_request", None), repr(ask))

    def test_other_methods_are_answered_in_json(self):
        for method in ("GET", "OPTIONS", "PUT", "DELETE", "PATCH", "TRACE", "BREW", "HEAD"):
            c = http.client.HTTPConnection(LOCAL_IPV4, PORT, timeout=5)
            try:
                c.request(method, "/realms?q=1")
                r = c.getresponse()
                body = r.read()
                self.assertEqual(r.status, 200, method)
                self.assertTrue(r.getheader("Content-Type", "").startswith("application/json"), method)
                if method != "HEAD":                            # a HEAD answer has no body to read
                    a = json.loads(body)
                    self.assertEqual((a["ok"], a["why"], a["ask"]), (False, "bad_request", None), method)
            finally:
                c.close()

    def test_head_has_no_body_and_deep_json_is_refused(self):
        s = socket.create_connection((LOCAL_IPV4, PORT), timeout=5)
        try:
            s.sendall(b"HEAD /realms HTTP/1.1\r\nHost: localhost\r\n\r\n")
            wire = b""
            while chunk := s.recv(65536):
                wire += chunk
        finally:
            s.close()
        head, _, rest = wire.partition(b"\r\n\r\n")
        self.assertTrue(head.startswith(b"HTTP/1.1 200"))
        self.assertIn(b"application/json", head)
        self.assertEqual(rest, b"")                               # the connection ends after the headers
        s = socket.create_connection((LOCAL_IPV4, PORT), timeout=5)
        try:                                                      # a header too long: refused by the HTTP layer
            s.sendall(b"HEAD /realms HTTP/1.1\r\nX-Long: " + b"a" * 70000 + b"\r\n\r\n")
            wire = b""
            while chunk := s.recv(65536):
                wire += chunk
        except ConnectionResetError:
            pass
        finally:
            s.close()
        head, _, rest = wire.partition(b"\r\n\r\n")
        self.assertTrue(head.startswith(b"HTTP/1.1 200"), head[:40])
        self.assertEqual(rest, b"")
        s = socket.create_connection((LOCAL_IPV4, PORT), timeout=5)
        try:                                                      # a request line refused before it names a method
            s.sendall(b"HEAD /realms HTTP/9.9\r\nHost: localhost\r\n\r\n")
            wire = b""
            while chunk := s.recv(65536):
                wire += chunk
        except ConnectionResetError:
            pass
        finally:
            s.close()
        head, sep, rest = wire.partition(b"\r\n\r\n")
        self.assertTrue(head.startswith(b"HTTP/1.1 200") and sep, wire[:60])     # a status line and headers
        self.assertEqual(rest, b"")                               # and no body for a HEAD
        deep = b'{"ask": 5, "x": ' + b"[" * 100000 + b"]" * 100000 + b"}"
        req = http.client.HTTPConnection(LOCAL_IPV4, PORT, timeout=10)
        try:
            req.request("POST", "/realms", body=deep, headers={"Content-Type": "application/json"})
            a = json.loads(req.getresponse().read())
        finally:
            req.close()
        self.assertEqual((a["ok"], a["why"], a["ask"]), (False, "bad_request", None))

    def test_the_log_holds_no_secret(self):
        p = Client().login("logged")
        hero = p.hero(1, "Bronwen")
        t = p.enter(hero)["ticket"]
        self.r1.ticket(t)
        proc.ask(PORT, f"/realms?{t}", {"session": p.session, "ask": 1})
        Client().call("/login", kind="test", name="x", key="a-wrong-key-marker")
        time.sleep(0.5)
        with open(os.path.join(home.logs, "service.log"), encoding="utf-8") as f:
            text = f.read()
        self.assertIn("/realm/ticket", text)
        for secret in (p.session, t, keys["test_login_key"], keys["realm_keys"]["1"], "a-wrong-key-marker",
                       "Bronwen"):
            self.assertFalse(secret in text, "the log holds a secret or a name")

    def test_too_fast(self):
        p = Client().login("quick")
        answers = [p.call("/realms", session=p.session) for _ in range(40)]
        self.assertTrue(any(a.get("why") == "too_fast" for a in answers))
        time.sleep(1.1)
        self.assertTrue(p.call("/realms", session=p.session)["ok"])

    def test_session_and_realm_unknown(self):
        p = Client().login("lost")
        self.refused(p.call("/realms", session="no such session"), "session_unknown")
        self.refused(p.call("/heroes", session=p.session, realm=9), "realm_unknown")
        self.refused(p.call("/heroes", session=p.session, realm="1"), "realm_unknown")
        p.call("/logout", session=p.session)
        self.refused(p.call("/realms", session=p.session), "session_unknown")

    def test_a_realm_that_never_said_hello(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        e = p.enter(hero)
        r3 = Realm(3)
        self.refused(r3.ticket(e["ticket"]), "realm_unknown")
        self.refused(r3.save(hero, 1, {}), "realm_unknown")
        self.refused(r3.leave(hero, 1, {}), "realm_unknown")
        self.refused(r3.beat([hero]), "realm_unknown")
        self.assertTrue(self.r1.ticket(e["ticket"])["ok"])       # its ticket is still good at its own realm

    def test_wrong_realm_key(self):
        a = Client().call("/realm/beat", realm=1, key=keys["realm_keys"]["2"], heroes=[])
        self.refused(a, "realm_refused")
        a = Client().call("/realm/hello", realm=11, key="x", name="n", address="a", limit=32, build="b", ai_names=[])
        self.refused(a, "realm_refused")
        self.refused(Client().call("/realm/hello", realm=1, key=keys["realm_keys"]["1"], name="n", address="a",
                                   limit=33, build="b", ai_names=[]), "realm_refused")


# ------------------------------------------------------------------------------------------------- 1. a name
class T1Names(Case):
    def test_taken_in_any_capitals(self):
        p = Client().login("one")
        p.hero(1, "Bronwen")
        for name in ("Bronwen", "bronwen", "BRONWEN", "bRoNwEn"):
            self.refused(p.call("/name", session=p.session, realm=1, name=name), "name_taken")
        self.refused(Client().login("two").create(1, "BRONWEN"), "name_taken")

    def test_taken_with_a_look_alike_letter(self):
        p = Client().login("one")
        p.hero(1, "Copex")
        self.refused(p.call("/name", session=p.session, realm=1, name="\u0421\u043e\u0440\u0435\u0445"), "name_taken")
        p.hero(1, "Arnold")
        self.refused(p.create(1, "Amold"), "name_taken")
        p.hero(1, "Zoe")
        self.refused(p.create(1, "Zoë"), "name_taken")

    def test_two_at_the_same_moment(self):
        players = [Client().login(f"racer{i}") for i in range(8)]
        for spelling in (["Fennick"] * 8, ["Ravelle", "RAVELLE", "ravelle", "Ravelle", "rAVELLE", "Ravelle",
                                           "RaVeLlE", "ravellE"]):
            gate = threading.Barrier(len(players))
            answers = [None] * len(players)

            def go(i):
                gate.wait()
                answers[i] = players[i].create(1, spelling[i])
            threads = [threading.Thread(target=go, args=(i,)) for i in range(len(players))]
            for t in threads:
                t.start()
            for t in threads:
                t.join()
            self.assertEqual(sum(a["ok"] for a in answers), 1, answers)
            self.assertTrue(all(a["why"] == "name_taken" for a in answers if not a["ok"]), answers)

    def test_same_name_on_another_realm_is_free(self):
        Realm(2).hello()
        p = Client().login("one")
        p.hero(1, "Bronwen")
        self.assertEqual(p.call("/name", session=p.session, realm=2, name="Bronwen"), {"ok": True, "ask": p.n,
                                                                                     "free": True})
        self.assertTrue(p.create(2, "Bronwen")["ok"])

    def test_the_rules(self):
        p = Client().login("one")
        for name, why in (("Ab", "name_short"), ("Abcdefghijklm", "name_long"), ("Bron wen", "name_letters"),
                          ("Bron9", "name_letters"), ("Br\u043enwen", "name_letters"), ("Thrall", "name_refused"),
                          ("Arthaz", "name_refused")):
            self.refused(p.call("/name", session=p.session, realm=1, name=name), why)
            self.refused(p.create(1, name), why)
        self.assertEqual(p.create(1, "jOSÉ")["hero"]["name"], "José")

    def test_an_ai_players_name(self):
        Realm(2).hello()
        self.r1.hello(ai=["Aelisse", "Sir Loaf"])
        p = Client().login("one")
        self.refused(p.call("/name", session=p.session, realm=1, name="aelisse"), "name_taken")
        self.assertTrue(p.call("/name", session=p.session, realm=2, name="Aelisse")["ok"])
        p.hero(1, "Maevra")
        self.assertEqual(self.r1.hello(ai=["Maevra", "Aelisse"])["clash"], ["Maevra"])


# ------------------------------------------------------------------------------------------------- 2. a hero
class T2AHero(Case):
    def test_made_listed_entered(self):
        p = Client().login("one")
        made = p.create(1, "Bronwen", race="orc", sex="female", cls="cl_mender")
        self.assertTrue(made["ok"], made)
        hero = made["hero"]
        self.assertEqual({k: hero[k] for k in ("name", "race", "sex", "class", "level", "place", "online",
                                               "last_played")},
                         {"name": "Bronwen", "race": "orc", "sex": "female", "class": "cl_mender", "level": 1,
                          "place": "", "online": False, "last_played": None})
        listed = p.call("/heroes", session=p.session, realm=1)
        self.assertEqual((listed["most"], [h["id"] for h in listed["heroes"]]), (8, [hero["id"]]))
        realms = p.call("/realms", session=p.session)["realms"]
        self.assertEqual([(r["id"], r["up"], r["players"], r["limit"], r["my_heroes"]) for r in realms],
                         [(1, True, 0, 32, 1)])
        e = p.enter(hero["id"])
        self.assertEqual(e["address"], f"{LOCAL_IPV4}:{PORT_OFF + 1}")
        t = self.r1.ticket(e["ticket"])
        self.assertEqual((t["account"], t["hero"]["name"], t["hero"]["identity"]["class"], t["record"]["version"],
                          t["record"]["sections"]), (p.account, "Bronwen", "cl_mender", 1, {}))   # each admission: +1
        listed = p.call("/heroes", session=p.session, realm=1)["heroes"]
        self.assertTrue(listed[0]["online"])
        self.assertIsNotNone(listed[0]["last_played"])
        self.assertEqual(p.call("/realms", session=p.session)["realms"][0]["players"], 1)
        self.refused(p.enter(hero["id"]), "hero_online")
        self.refused(Client().login("one").enter(hero["id"]), "hero_online")   # a second login of the same account

    def test_back_after_a_lost_line(self):
        # The beat tells a realm whose players ask to come in again; asking changes nothing else, and frees nobody.
        p = Client().login("one")
        hero, other = p.hero(1, "Bronwen"), p.hero(1, "Corwin")
        self.r1.ticket(p.enter(hero)["ticket"])
        self.r1.ticket(p.enter(other)["ticket"])
        self.assertEqual(self.r1.beat([hero, other])["back"], [])
        self.refused(Client().login("two").enter(hero), "hero_unknown")
        self.assertEqual(self.r1.beat([hero, other])["back"], [])         # nobody else's asking counts
        self.refused(p.enter(hero), "hero_online")
        first = self.r1.visits[hero]
        self.assertEqual(self.r1.beat([hero, other])["back"], [{"hero": hero, "visit": first}])
        self.refused(p.enter(hero), "hero_online")                        # (still refused, until the realm lets him go)
        t = self.r1.leave(hero, 1, {"hero": {"v": 1}})
        self.assertTrue(t["ok"], t)
        self.assertEqual(self.r1.beat([other])["back"], [])               # he is in no beat any more
        self.assertTrue(self.r1.ticket(p.enter(hero)["ticket"])["ok"])
        back = self.r1.beat([hero, other])["back"]                        # what he asked for then names the visit of then
        self.assertTrue(self.r1.visits[hero] != first and back in ([], [{"hero": hero, "visit": first}]), back)

    def test_not_his_hero(self):
        a, b = Client().login("one"), Client().login("two")
        hero = a.hero(1, "Bronwen")
        self.refused(b.enter(hero), "hero_unknown")
        self.refused(a.enter(99999), "hero_unknown")
        self.refused(a.enter("1"), "hero_unknown")

    def test_too_many_heroes(self):
        p = Client().login("one")
        for name in ("Abelard", "Bertil", "Cosmin", "Dorian", "Eldric", "Fabien", "Gaspard", "Hadrian"):
            p.hero(1, name)
        self.refused(p.create(1, "Ignatius"), "too_many_heroes")
        Realm(2).hello()
        self.assertTrue(p.create(2, "Ignatius")["ok"])

    def test_identity_refused(self):
        p = Client().login("one")
        for identity in ({"race": "invalid_test_race", "sex": "male", "class": "cl_knight"},
                         {"race": "human", "sex": "other", "class": "cl_knight"},
                         {"race": "human", "sex": "male", "class": "cl_nothing"},
                         {"race": "human", "sex": "male", "class": "cl_knight", "guild": "x"},
                         {"race": "human", "sex": "male", "class": "cl_knight", "look": "x" * 10},
                         {"race": "human", "sex": "male", "class": "cl_knight", "look": {"x": "y" * 5000}},
                         {"race": ["human"], "sex": "male", "class": "cl_knight"},
                         {"race": "human", "sex": {"a": 1}, "class": "cl_knight"},
                         {"race": "human", "sex": "male", "class": ["cl_knight"]},
                         "human"):
            self.refused(p.call("/heroes/create", session=p.session, realm=1, name="Bronwen", identity=identity),
                         "identity_refused")


# ------------------------------------------------------------------------------------------------- 3. a ticket
class T3Tickets(Case):
    def test_used_twice(self):
        """A ticket lets a hero in once. The same realm process asking again while that visit lasts (its answer was
        lost) gets the same admission back, not a second one; once the visit is over, ticket_used."""
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        e = p.enter(hero)
        first = self.r1.ticket(e["ticket"])
        self.assertTrue(first["ok"] and not first["again"], first)
        again = self.r1.ticket(e["ticket"])
        self.assertTrue(again["ok"] and again["again"], again)
        self.assertEqual((again["visit"], again["record"]["version"]), (first["visit"], first["record"]["version"]))
        v = self.r1.save(hero, first["record"]["version"], {"hero": {"n": 1}})["version"]
        again = self.r1.ticket(e["ticket"])
        self.assertEqual((again["visit"], again["record"]["version"]), (first["visit"], v))   # the record as it is now
        self.assertTrue(self.r1.leave(hero, v, {"hero": {"n": 1}})["ok"])
        self.refused(self.r1.ticket(e["ticket"]), "ticket_used")
        self.assertIsNone(record(hero)[4])
        self.refused(self.r1.ticket("no such ticket"), "ticket_unknown")

    def test_at_another_realm(self):
        r2 = Realm(2)
        r2.hello()
        p = Client().login("one")
        e = p.enter(p.hero(1, "Bronwen"))
        self.refused(r2.ticket(e["ticket"]), "wrong_realm")
        self.assertTrue(self.r1.ticket(e["ticket"])["ok"])

    def test_a_new_entry_ends_the_last_ticket(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        first = p.enter(hero)["ticket"]
        second = p.enter(hero)["ticket"]
        self.refused(self.r1.ticket(first), "ticket_unknown")
        self.assertTrue(self.r1.ticket(second)["ok"])

    def test_the_line(self):
        """The game names its line at the realm's door and not its ticket; the realm gets the key the game has. It uses
        nothing up, gives no key for a ticket that would be refused, and no key to another realm."""
        r2 = Realm(2)
        r2.hello()
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        e = p.enter(hero)
        line = lambda realm, name: realm.rcall("/realm/line", line=name)
        self.assertRegex(e["line"], r"^[0-9a-f]{32}$")
        self.assertRegex(e["line_key"], r"^[0-9a-f]{64}$")
        self.assertFalse(e["line"] in e["line_key"] or e["line"] in e["ticket"])
        for _ in range(2):
            a = line(self.r1, e["line"])
            self.assertTrue(a["ok"], a)
            self.assertTrue(a["line_key"] == e["line_key"])             # (assertEqual would print both)
            self.assertFalse("ticket" in a)
        self.refused(line(r2, e["line"]), "wrong_realm")
        for nobodys in ("0" * 32, e["line"].upper() + "x", e["line"][:31], e["ticket"], "", None, 7, "%" * 32):
            self.refused(line(self.r1, nobodys), "ticket_unknown")
        self.refused(self.r1.call("/realm/line", realm=1, key="x" * 32, instance=self.r1.instance, line=e["line"]), "realm_refused")
        self.refused(self.r1.rcall("/realm/line", line=e["line"], instance=new_instance()), "realm_replaced")
        t = self.r1.ticket(e["ticket"])
        self.assertTrue(t["ok"], t)
        self.refused(line(self.r1, e["line"]), "ticket_used")
        self.assertTrue(self.r1.leave(hero, t["record"]["version"], {})["ok"])
        second, third = p.enter(hero), p.enter(hero)
        self.assertEqual(len({e["line"], second["line"], third["line"]}), 3)
        self.refused(line(self.r1, second["line"]), "ticket_unknown")   # a new entry ends the last ticket, its line too
        self.assertTrue(line(self.r1, third["line"])["ok"])
        with admin() as c:
            c.execute("UPDATE tickets SET made = made - interval '31 seconds'")
        self.refused(line(self.r1, third["line"]), "ticket_old")
        with admin() as c:
            c.execute("UPDATE tickets SET made = made - interval '10 minutes'")
        self.refused(line(self.r1, third["line"]), "ticket_unknown")

    def test_after_30_seconds(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        early = p.enter(hero)["ticket"]
        time.sleep(29)
        self.r1.beat()
        t = self.r1.ticket(early)
        self.assertTrue(t["ok"])                                # 29 s: still good
        self.assertTrue(self.r1.leave(hero, t["record"]["version"], {})["ok"])
        late = p.enter(hero)["ticket"]
        time.sleep(31)
        self.refused(self.r1.ticket(late), "ticket_old")
        self.assertIsNone(record(hero)[4])                      # and the hero is not let in


# ------------------------------------------------------------------------------------------------- 4. versions
class T4Versions(Case):
    def test_an_old_save_is_refused(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        v = self.r1.join(p, hero)
        self.assertEqual(v, 1)                                   # the first admission
        v1 = self.r1.save(hero, v, {"hero": {"n": 1}, "combat": {"silver": 10}}, level=2, place="riftway")
        self.assertEqual(v1["version"], 2)
        late = self.r1.save(hero, v, {"hero": {"n": 0}}, level=1, place="yard")
        self.refused(late, "version_old")
        self.assertEqual(late["version"], 2)                    # the version the service has
        self.assertEqual(record(hero)[:4], (2, {"hero": {"n": 1}, "combat": {"silver": 10}}, 2, "riftway"))
        self.refused(self.r1.leave(hero, v, {}), "version_old")
        self.assertEqual(record(hero)[4], 1)                     # still in the realm's world
        self.assertEqual(self.r1.leave(hero, 2, {"hero": {"n": 2}}, level=3)["version"], 3)
        self.assertEqual(record(hero)[0:3] + (record(hero)[4],), (3, {"hero": {"n": 2}}, 3, None))

    def test_an_earlier_visit_cannot_touch_the_next(self):
        """A save or leave of an earlier visit, late, after the hero was let in again: not_here, it changes nothing
        and learns nothing of the new visit, even with the new visit's version."""
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        v1 = self.r1.join(p, hero)
        first = self.r1.visits[hero]
        time.sleep(5.5)
        self.r1.beat([])                                         # the realm lost him: its beat frees him
        self.assertIsNone(record(hero)[4])
        v2 = self.r1.join(p, hero)
        second = self.r1.visits[hero]
        self.assertEqual((second, v2), (first + 1, v1 + 1))
        for late in (self.r1.save(hero, v1, {"hero": {"n": "old"}}, visit=first),
                     self.r1.save(hero, v2, {"hero": {"n": "old"}}, visit=first),
                     self.r1.leave(hero, v2, {"hero": {"n": "old"}}, visit=first)):
            self.refused(late, "not_here")
            self.assertNotIn("version", late)
        self.assertEqual(record(hero)[0:2] + (record(hero)[4],), (v2, {}, 1))
        self.assertTrue(self.r1.save(hero, v2, {"hero": {"n": 1}})["ok"])     # the new visit saves

    def test_who_may_save(self):
        r2 = Realm(2)
        r2.hello()
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        self.refused(self.r1.save(hero, 0, {}), "not_here")       # not entered
        self.r1.join(p, hero)
        self.refused(r2.save(hero, 0, {}), "not_here")             # another realm
        self.refused(self.r1.save(99999, 0, {}), "hero_unknown")
        self.refused(self.r1.save(hero, 0, {"Bad Name": 1}), "bad_request")
        self.refused(self.r1.save(hero, 0, []), "bad_request")


# ------------------------------------------------------------------------------------------------- 5. stopped mid-save
def payload(n, size):
    """A save whose every section names the same number: a record is whole when they all agree with its version."""
    return {name: {"n": n, "fill": chr(97 + i) * size} for i, name in enumerate(("hero", "combat", "quests",
                                                                                  "ui_help"))}


class Saver(threading.Thread):
    """A realm saving one hero again and again until told to stop. acked is the last version the service said it
    has; the one save then on its way, if any, would make it acked + 1."""

    def __init__(self, hero, version, size, realm):
        super().__init__(daemon=True)
        self.hero, self.acked, self.size, self.realm = hero, version, size, realm
        self.outstanding = None                                   # the version the save on its way would make
        self.sent = 0                                             # saves sent so far
        self.took = []                                            # how long each acknowledged save took
        self.stop = threading.Event()
        self.error = None

    def run(self):
        try:
            r = self.realm
            while not self.stop.is_set():
                v = self.acked
                body = payload(v + 1, self.size)
                t0 = time.monotonic()
                self.outstanding = v + 1
                self.sent += 1
                try:
                    a = r.save(self.hero, v, body, level=v + 2, place=f"p{v + 1}")
                except (OSError, http.client.HTTPException):    # the service is gone: that save may be in or not
                    time.sleep(0.05)
                    continue
                if a["ok"]:
                    self.acked, self.outstanding = a["version"], None
                    self.took.append(time.monotonic() - t0)
                elif a["why"] == "version_old":                   # its last answer was lost: the service says where
                    self.acked, self.outstanding = a["version"], None
                elif a["why"] == "unavailable":                   # the database is gone: that save may be in or not
                    time.sleep(0.05)
                else:
                    raise AssertionError(f"a save refused: {a['why']}")
        except BaseException as e:                                # the test's own thread raises it
            self.error = e


class T5StoppedMidSave(Case):
    """The service or the database stopped while a save is on its way. Afterwards the record is the last save the realm
    was told went in, or the one save then on its way, and whole. Round 1 holds that save at the hero's row (it waits
    for a lock the test holds); the other rounds stop at points spread over the time a save takes, from just after
    it leaves to past its answer, so they fall before, at and after its commit."""
    SIZE = 400_000
    NAMES = ("hero", "combat", "quests", "ui_help")

    def check_whole(self, hero, admitted):
        version, sections, level, place, online = record(hero)
        if version == admitted:                                   # no save yet since the hero was let in
            self.assertEqual((sections, level), ({}, 1))
            return
        self.assertEqual((level, place), (version + 1, f"p{version}"))
        self.assertEqual(set(sections), set(self.NAMES))
        for i, name in enumerate(self.NAMES):
            self.assertTrue(sections[name] == {"n": version, "fill": chr(97 + i) * self.SIZE},
                            f"{name} is not the save that made version {version}")

    def wait_for(self, done, seconds, what):
        end = time.monotonic() + seconds
        while not done():
            if time.monotonic() > end:
                self.fail(f"waited {seconds} s for {what}")
            time.sleep(0.002)

    def held_at_the_row(self, w, hero):
        """Takes the hero's row and waits until the next save waits for it. Gives the connection that holds it."""
        held = admin(autocommit=False)
        held.execute("SELECT 1 FROM heroes WHERE id = %s FOR UPDATE", (hero,))
        with admin() as look:
            self.wait_for(lambda: w.error or look.execute(
                "SELECT count(*) FROM pg_stat_activity WHERE datname = %s AND wait_event_type = 'Lock'",
                (pg.DATABASE,)).fetchone()[0] == 1, 30, "the save to wait at the row")
        return held

    def rounds(self, stop_it, start_it, n):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        admitted = self.r1.join(p, hero)
        kept = 0
        for i in range(n):
            w = Saver(hero, record(hero)[0], self.SIZE, self.r1.twin())
            held = None
            w.start()
            try:
                self.wait_for(lambda: len(w.took) >= 3 or w.error, 60, "three saves")
                if i == 0:
                    held = self.held_at_the_row(w, hero)
                else:
                    n0 = w.sent
                    self.wait_for(lambda: w.sent > n0 or w.error, 30, "the next save")
                    time.sleep(statistics.median(w.took) * 1.5 * (i - 0.5) / (n - 1))
                stop_it()
            finally:
                w.stop.set()
                w.join(60)
                if held is not None:
                    try:
                        held.rollback()                           # the waiting save may now go in, or was ended
                    except psycopg.Error:
                        pass                                      # the database was stopped under it
                    held.close()
            self.assertFalse(w.is_alive(), "the saving thread did not end")
            if w.error is not None:
                raise w.error
            start_it()
            version = record(hero)[0]
            allowed = {w.acked} | ({w.outstanding} if w.outstanding is not None else set())
            self.assertIn(version, allowed, "neither the last save answered nor the one on its way")
            kept += version != w.acked
            self.check_whole(hero, admitted)
            self.r1.beat([hero])
        print(f"\n  {self.id()}: {n} rounds; the save on its way went in {kept} times, not {n - kept} times",
              file=sys.stderr)
        self.a_lost_answer(hero, stop_it, start_it, admitted)
        # After the last round the service takes saves again.
        v = record(hero)[0]
        self.assertTrue(self.r1.save(hero, v, payload(v + 1, self.SIZE), level=v + 2, place=f"p{v + 1}")["ok"])
        self.check_whole(hero, admitted)

    def a_lost_answer(self, hero, stop_it, start_it, admitted):
        """A save that went in and whose answer never came back: sent by hand on a socket whose answer is never read,
        stopped once the record shows it. After the restart the record is exactly that save, and the realm, sending
        it again, learns it went in (version_old with the new version)."""
        v = record(hero)[0]
        body = {"ask": 1, "realm": 1, "key": keys["realm_keys"]["1"], "instance": self.r1.instance, "hero": hero,
                "visit": self.r1.visits[hero], "version": v, "sections": payload(v + 1, self.SIZE), "level": v + 2,
                "place": f"p{v + 1}"}
        data = json.dumps(body).encode("utf-8")
        s = socket.create_connection((LOCAL_IPV4, PORT), timeout=10)
        try:
            s.sendall(b"POST /realm/save HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\n"
                      b"Content-Length: %d\r\n\r\n" % len(data) + data)
            self.wait_for(lambda: record(hero)[0] == v + 1, 30, "the save to go in")
            stop_it()
        finally:
            s.close()
        start_it()
        version, sections, level, place, online = record(hero)
        self.assertEqual((version, level, place, online), (v + 1, v + 2, f"p{v + 1}", 1))
        self.check_whole(hero, admitted)
        again = self.r1.save(hero, v, payload(v + 1, self.SIZE), level=v + 2, place=f"p{v + 1}")
        self.refused(again, "version_old")
        self.assertEqual(again["version"], v + 1)

    def test_the_service_stopped(self):
        def stop_it():
            proc.stop_service(home)

        def start_it():
            start_service()
        self.rounds(stop_it, start_it, 6)

    def test_the_database_stopped(self):
        def stop_it():
            home.stop("immediate")

        def start_it():
            home.start()
            for _ in range(50):
                try:
                    if self.r1.beat([1])["ok"]:
                        return
                except OSError:
                    pass
                time.sleep(0.2)
        self.rounds(stop_it, start_it, 5)


# ------------------------------------------------------------------------------------------------- 6. realms
class T6Realms(Case):
    def test_no_beat_then_down_then_hello(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        self.r1.join(p, hero)
        self.r1.beat([hero])
        time.sleep(10)
        self.r1.beat([hero])
        time.sleep(10)
        self.assertTrue(p.call("/realms", session=p.session)["realms"][0]["up"])     # 10 s since the last beat
        time.sleep(6)
        realm = p.call("/realms", session=p.session)["realms"][0]
        self.assertEqual((realm["up"], realm["players"]), (False, 0))
        self.assertFalse(p.call("/heroes", session=p.session, realm=1)["heroes"][0]["online"])
        self.refused(p.enter(hero), "realm_down")
        self.r1.restart()                                     # the realm is back after a restart
        self.assertTrue(p.enter(hero)["ok"])

    def test_a_beat_frees_who_is_gone(self):
        p = Client().login("one")
        a, b = p.hero(1, "Bronwen"), p.hero(1, "Cosmin")
        self.r1.join(p, a)
        time.sleep(5.5)
        self.r1.join(p, b)
        self.r1.beat([])                  # neither is in the realm's world; b was let in less than a beat ago
        online = {h["id"]: h["online"] for h in p.call("/heroes", session=p.session, realm=1)["heroes"]}
        self.assertEqual(online, {a: False, b: True})
        self.assertTrue(p.enter(a)["ok"])

    def test_a_late_beat_frees_nobody_let_in_after_it(self):
        p = Client().login("one")
        a, b = p.hero(1, "Bronwen"), p.hero(1, "Cosmin")
        self.r1.join(p, a)
        upto_then = self.r1.upto
        self.r1.join(p, b)
        time.sleep(5.5)
        self.assertTrue(self.r1.beat([a], upto=upto_then)["ok"])  # a beat taken before b came in, late on its way
        self.assertEqual((record(a)[4], record(b)[4]), (1, 1))
        self.r1.beat([a])                                         # a beat that covers b's visit and lacks him
        self.assertEqual((record(a)[4], record(b)[4]), (1, None))

    def test_upto_waits_for_every_answer(self):
        """The first admission's answer is lost: the realm's upto stays below it, so a beat frees nobody; asked again,
        the answer comes and upto covers both. Time alone frees nobody: a lost answer keeps its hero in the world until
        the realm asks again (as it must) and a beat covers him."""
        p = Client().login("one")
        a, b, c = p.hero(1, "Bronwen"), p.hero(1, "Cosmin"), p.hero(1, "Dorin")
        ea, eb, ec = p.enter(a), p.enter(b), p.enter(c)
        self.assertTrue(self.r1.rcall("/realm/ticket", ticket=ea["ticket"])["ok"])     # its answer is lost
        before = self.r1.upto
        self.assertTrue(self.r1.ticket(eb["ticket"])["ok"])
        self.assertEqual(self.r1.upto, before)                    # b's answer came, a's did not: upto waits
        time.sleep(5.5)
        self.r1.beat([b])
        self.assertEqual((record(a)[4], record(b)[4]), (1, 1))
        again = self.r1.ticket(ea["ticket"])                      # asked again: the same admission
        self.assertTrue(again["ok"] and again["again"], again)
        self.assertEqual(self.r1.upto, before + 2)
        self.assertTrue(self.r1.rcall("/realm/ticket", ticket=ec["ticket"])["ok"])     # lost again
        time.sleep(13)
        self.r1.beat([a, b])
        self.assertEqual(record(c)[4], 1)                         # 13 s on, a beat that does not cover him
        self.assertTrue(self.r1.ticket(ec["ticket"])["again"])    # the realm asks again
        self.assertEqual(self.r1.upto, before + 3)
        self.r1.beat([a, b])                                      # his player had gone: the beat covers and frees him
        self.assertEqual((record(a)[4], record(b)[4], record(c)[4]), (1, 1, None))

    def test_an_old_beat_arriving_last(self):
        """A beat taken before an admission, late on its way, arrives after newer beats: it frees nobody let in after
        it, however late."""
        p = Client().login("one")
        a, b = p.hero(1, "Bronwen"), p.hero(1, "Cosmin")
        self.r1.join(p, a)
        upto_then = self.r1.upto
        self.r1.join(p, b)
        time.sleep(5.5)
        self.assertTrue(self.r1.beat([a, b])["ok"])
        self.assertTrue(self.r1.beat([a], upto=upto_then)["ok"])  # the old beat, last
        self.assertEqual((record(a)[4], record(b)[4]), (1, 1))

    def test_a_late_hello_of_a_replaced_process(self):
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        old = self.r1.twin()
        self.r1.restart()
        self.r1.join(p, hero)
        late = old.rcall("/realm/hello", name="Test realm 1", address=f"{LOCAL_IPV4}:1", limit=32, build="test",
                         ai_names=[])
        self.refused(late, "realm_replaced")
        self.assertEqual(record(hero)[4], 1)                      # the current process's hero stays in its world
        self.assertTrue(self.r1.beat([hero])["ok"])

    def test_a_late_first_hello_of_an_earlier_process(self):
        """A process started, sent its first hello and stopped; the next one said hello first. The late hello names
        an earlier start, so it is refused and frees nobody."""
        p = Client().login("one")
        hero = p.hero(1, "Bronwen")
        earlier = Realm(1, instance=new_instance(int(time.time() * 1000) - 60000))
        self.r1.restart()
        self.r1.join(p, hero)
        late = earlier.rcall("/realm/hello", name="Test realm 1", address=f"{LOCAL_IPV4}:1", limit=32, build="test",
                             ai_names=[])
        self.refused(late, "realm_replaced")
        self.assertEqual(record(hero)[4], 1)
        self.assertTrue(self.r1.beat([hero])["ok"])
        for bad in ("abcdefgh", "123-abcdefgh", ""):              # no start time: refused at the door
            self.refused(self.r1.rcall("/realm/hello", instance=bad, name="x", address=f"{LOCAL_IPV4}:1", limit=32,
                                       build="test", ai_names=[]), "realm_refused")
        self.assertTrue(self.r1.beat([hero])["ok"])               # the present process is still the realm's

    def test_two_first_hellos_at_once(self):
        at = int(time.time() * 1000)                              # two processes started at the same moment
        x, y = Realm(4, instance=new_instance(at)), Realm(4, instance=new_instance(at))
        together(lambda: x.hello(), lambda: y.hello())
        beats = [x.beat(), y.beat()]
        self.assertEqual(sorted(a["ok"] for a in beats), [False, True])
        self.assertEqual([a["why"] for a in beats if not a["ok"]], ["realm_replaced"])

    def test_two_first_hellos_of_one_process_at_once(self):
        x = Realm(5)
        answers = together(lambda: x.hello(), lambda: x.twin().hello())
        self.assertEqual(sorted(a["again"] for a in answers), [False, True])
        self.assertTrue(x.beat()["ok"])

    def test_a_hello_again_from_the_same_process(self):
        p = Client().login("one")
        hero, other = p.hero(1, "Bronwen"), p.hero(1, "Cosmin")
        self.r1.join(p, hero)
        e = p.enter(other)
        self.assertTrue(self.r1.hello()["again"])
        self.assertEqual(record(hero)[4], 1)                      # still in the realm's world
        self.assertTrue(self.r1.ticket(e["ticket"])["ok"])        # and the waiting ticket still good

    def test_a_replaced_process_changes_nothing(self):
        p = Client().login("one")
        hero, other = p.hero(1, "Bronwen"), p.hero(1, "Cosmin")
        old = self.r1.twin()
        v = self.r1.join(p, hero)
        e = p.enter(other)
        self.assertFalse(self.r1.restart()["again"])              # a new process of realm 1 says hello
        self.assertIsNone(record(hero)[4])                        # none of the old one's heroes is in its world
        for a in (old.beat([hero]), old.save(hero, v, {"hero": {"n": "old"}}), old.leave(hero, v, {}),
                  old.ticket(e["ticket"]), old.beat([], upto=10 ** 6),
                  Client().call("/realm/beat", realm=1, key=keys["realm_keys"]["1"], heroes=[], upto=0)):
            self.refused(a, "realm_replaced")
        self.assertEqual(record(hero)[0:2], (v, {}))
        self.r1.join(p, hero)                                     # the new process lets him in again
        self.refused(old.beat([], upto=10 ** 6), "realm_replaced")
        self.assertEqual(record(hero)[4], 1)                      # the old process's beat freed nobody

    def test_32_fill_a_realm(self):
        players = [Client().login(f"full{i:02d}") for i in range(34)]
        heroes = [pl.hero(1, "Hero" + "".join(chr(97 + int(c)) for c in f"{i:02d}")) for i, pl in enumerate(players)]
        versions = {}
        for pl, hero in zip(players[:31], heroes[:31]):
            versions[hero] = self.r1.join(pl, hero)
        waiting = players[31].enter(heroes[31])                       # 31 in the world and 1 ticket: 32
        self.assertTrue(waiting["ok"])
        self.refused(players[32].enter(heroes[32]), "realm_full")
        self.assertTrue(self.r1.ticket(waiting["ticket"])["ok"])
        self.refused(players[32].enter(heroes[32]), "realm_full")
        realm = players[0].call("/realms", session=players[0].session)["realms"][0]
        self.assertEqual((realm["players"], realm["limit"]), (32, 32))
        self.assertTrue(self.r1.leave(heroes[0], versions[heroes[0]], {})["ok"])
        self.assertTrue(players[32].enter(heroes[32])["ok"])
        self.refused(players[33].enter(heroes[33]), "realm_full")


# ------------------------------------------------------------------------------------------------- 7. restarted
def some_heroes(realm, n=5):
    """n accounts, each with a hero in the realm's world and two saves; gives {hero: what the service must keep}."""
    kept = {}
    for i in range(n):
        p = Client().login(f"keeper{i}")
        hero = p.hero(1, "Keeper" + chr(97 + i))
        v = realm.join(p, hero)
        sections = {"hero": {"i": i, "name": "éè \u65e5\u672c"}, "combat": {"silver": 100 + i,
                                                                                     "bag": list(range(i))}}
        v = realm.save(hero, v, sections, level=3 + i, place=f"place{i}")["version"]
        v = realm.leave(hero, v, sections, level=3 + i, place=f"place{i}")["version"]
        kept[hero] = (v, sections, 3 + i, f"place{i}", None)
    return kept


class T7Restarted(Case):
    def test_everything_is_there(self):
        kept = some_heroes(self.r1)
        p = Client().login("keeper0")
        child = int(proc._record(home)["child"])
        proc.stop_service(home)
        self.assertFalse(proc.answers(PORT))
        self.assertFalse(proc.alive(child), "the process that held the port still runs")
        home.stop()
        self.assertFalse(home.running())
        home.start()
        start_service()
        for hero, want in kept.items():
            self.assertEqual(record(hero), want)
        self.r1.hello()
        listed = p.call("/heroes", session=p.session, realm=1)["heroes"]    # the session lived through it too
        self.assertEqual([(h["name"], h["level"], h["place"]) for h in listed], [("Keepera", 3, "place0")])
        v = self.r1.join(p, listed[0]["id"])
        self.assertEqual(v, kept[listed[0]["id"]][0] + 1)                    # the record as kept, let in once more


# ------------------------------------------------------------------------------------------------- 8. copies
class T8Copies(Case):
    def test_copy_emptied_brought_back(self):
        kept = some_heroes(self.r1)
        leaver = Client().login("leaver")
        copy = os.path.join(HOME, "backups", "test-copy.dump")
        from .mail_cases import address, player
        email, password = address(), secrets.token_urlsafe(16)
        self.assertTrue(player("/register", local=True, email=email, password=password)["ok"])
        self.assertEqual(home.query("SELECT count(*) FROM account_codes").strip(), "1")
        run = [sys.executable, RUN_PY, "--home", HOME, "--db-port", str(DB_PORT), "--port", str(PORT)]
        subprocess.run(run[:2] + ["backup"] + run[2:] + ["--to", copy], check=True, capture_output=True)
        self.assertTrue(os.path.getsize(copy) > 0)
        listing = subprocess.check_output([pg.tool("pg_restore"), "--list", copy], text=True)
        for name in ("account_codes", "sessions", "tickets"):
            self.assertFalse(f"TABLE DATA public {name} " in listing)
        self.assertTrue(pg.rights_are_only_this_users(copy), "another may read the copy")
        self.assertTrue(leaver.call("/logout", session=leaver.session)["ok"])     # logged out after the copy
        reset()
        self.assertEqual([record(h) for h in kept], [None] * len(kept))
        r = subprocess.run(run[:2] + ["restore", copy] + run[2:], capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0, "a restore while the service runs must be refused")
        proc.stop_service(home)
        # A restore cut short leaves its mark, and the service does not start until a restore ends.
        pg.write_private(home.restore_mark, "a test's unfinished restore\n")
        with self.assertRaises(RuntimeError):
            start_service()
        r = subprocess.run(run[:2] + ["start", "--test-logins"] + run[2:], capture_output=True, text=True)
        self.assertEqual(r.returncode, 1)
        self.assertFalse(proc.answers(PORT))
        old_key = keys["realm_keys"]["1"]
        subprocess.run(run[:2] + ["restore", copy] + run[2:], check=True, capture_output=True)
        self.assertFalse(home.restore_unfinished())
        reload_keys()
        self.assertTrue(keys["realm_keys"]["1"] != old_key, "the restore gave realm 1 no new key")
        start_service()
        self.assertEqual(home.query("SELECT count(*) FROM account_codes").strip(), "0")
        self.refused(player("/login", local=True, email=email, password=password, kind="email"),
                     "email_unconfirmed")
        for hero, want in kept.items():
            self.assertEqual(record(hero), want)
        self.refused(leaver.call("/realms", session=leaver.session), "session_unknown")   # it stays logged out
        p = Client().login("keeper3")
        self.assertFalse(p.call("/realms", session=p.session)["realms"][0]["up"])    # down until its next hello
        # The copy brought back an older world: no realm process from before it may call (each has a new key), and
        # the process the copy knew is retired as well.
        hello = dict(name="Test realm 1", address=f"{LOCAL_IPV4}:1", limit=32, build="test", ai_names=[])
        self.refused(Client().call("/realm/hello", realm=1, key=old_key, instance=new_instance(), **hello),
                     "realm_refused")
        self.refused(self.r1.rcall("/realm/hello", **hello), "realm_replaced")
        self.refused(self.r1.rcall("/realm/beat", instance="", heroes=[], upto=0), "realm_unknown")
        self.r1.restart()
        hero = p.call("/heroes", session=p.session, realm=1)["heroes"][0]["id"]
        self.assertEqual(self.r1.join(p, hero), kept[hero][0] + 1)
        self.refused(Client().login("newcomer").create(1, "Keeperb"), "name_taken")


    def test_which_copies_are_cleaned_away(self):
        day, hour = datetime.timedelta(days=1), datetime.timedelta(hours=1)
        now = datetime.datetime(2026, 12, 13, 12)
        times = sorted((now - d * day - h * hour for d in range(20) for h in range(6)), reverse=True)
        gone = copies.old(times, 8, 14)
        kept = [t for t in times if t not in gone]
        self.assertEqual(kept[:8], times[:8])                                  # the newest 8: today's 6, yesterday's last 2
        self.assertEqual(kept[8:], [now - d * day for d in range(2, 14)])      # then each day's last one, 14 days in all
        self.assertEqual(copies.old(times[:3], 8, 0), [])
        self.assertEqual(copies.old(times, 1, 0), times[1:])

    def test_copies_made_by_themselves(self):
        kept = some_heroes(self.r1)
        other = os.path.join(HOME, "backups", "another-disk")
        os.makedirs(other, exist_ok=True)
        named = os.path.join(HOME, "backups", "before-update-20200101-000000.dump")
        for path in (named, os.path.join(home.backups, "accounts-20200101-000000.dump")):
            open(path, "wb").close()
        said = []
        copies.again_and_again(home, other, 1, 1, 0, log=said.append, stop=lambda: len(said) >= 2)
        self.assertEqual([("a copy, read whole" in s) for s in said], [True, True], said)
        mine, there = copies.made(home.backups), copies.made(other)
        self.assertEqual((len(mine), len(there)), (1, 1))                      # the newest only: keep 1, no days
        self.assertTrue(os.path.exists(named), "a copy with a name of its own was cleaned away")
        self.assertEqual(copies.digest(mine[0][1]), copies.digest(there[0][1]))
        self.assertTrue(pg.rights_are_only_this_users(there[0][1]))
        self.assertTrue(copies.age(home) < 600)
        # No session and no ticket is in it: whoever finds a copy can be nobody.
        text = subprocess.run([pg.tool("pg_restore"), "-f", "-", there[0][1]], capture_output=True, text=True,
                              encoding="utf-8", env=pg.clean_env()).stdout
        for table, rows in (("heroes", True), ("sessions", False), ("tickets", False), ("account_codes", False)):
            self.assertEqual(f"COPY public.{table} " in text, rows, table)
        # A copy cut short is found at once, is no copy, and cleans nothing away.
        with open(there[0][1], "rb") as f:
            whole = f.read()
        short = os.path.join(home.backups, "short.dump")
        with open(short, "wb") as f:
            f.write(whole[:len(whole) * 2 // 3])
        self.assertTrue(pg.copy_is_whole(mine[0][1]) and not pg.copy_is_whole(short))
        with self.assertRaises(SystemExit):
            home.restore(short)
        self.assertFalse(home.restore_unfinished())                            # (refused before anything was changed)
        was, pg.copy_is_whole = pg.copy_is_whole, lambda path: False
        try:
            del said[:]
            copies.again_and_again(home, other, 1, 1, 0, log=said.append, stop=lambda: bool(said))
        finally:
            pg.copy_is_whole = was
        self.assertIn("NO COPY", said[0])
        self.assertEqual((copies.made(home.backups), copies.made(other)), (mine, there))
        # A folder is one database's: the cleaning of one would take the other's copies.
        with open(os.path.join(other, "copies-of.json"), encoding="utf-8") as f:
            mark = f.read()
        os.remove(os.path.join(other, "copies-of.json"))
        self.assertRaises(RuntimeError, copies.claim, other, home)
        pg.write_private(os.path.join(other, "copies-of.json"), mark.replace("test", "tset"))
        self.assertRaises(RuntimeError, copies.claim, other, home)
        beside = os.path.join(home.path, "beside", "backups")                 # (another home's, which holds none yet)
        os.makedirs(beside)
        self.addCleanup(shutil.rmtree, os.path.dirname(beside))
        open(os.path.join(os.path.dirname(beside), os.path.basename(home.keys_file)), "w").close()
        self.assertRaises(RuntimeError, copies.claim, beside, home)
        # The one from the other disk is brought back.
        proc.stop_service(home)
        with admin() as c:
            c.execute("UPDATE heroes SET level = 7")
        kept_copy = home.restore(there[0][1])
        with open(os.path.join(home.path, "restored-from.json"), encoding="utf-8") as f:
            self.assertEqual(json.load(f)["copy"], os.path.realpath(there[0][1]))
        reload_keys()
        start_service()
        # The state it replaced is kept.
        self.assertIn("before-restore-", kept_copy)
        text = subprocess.run([pg.tool("pg_restore"), "-f", "-", kept_copy], capture_output=True, text=True, encoding="utf-8",
                              env=pg.clean_env()).stdout
        rows = text.split("COPY public.heroes ")[1].split("\n\\.")[0].splitlines()[1:]
        at = text.split("COPY public.heroes (")[1].split(")")[0].split(", ").index("level")
        self.assertEqual({row.split("\t")[at] for row in rows}, {"7"})
        for hero, want in kept.items():
            self.assertEqual(record(hero), want)

    def test_a_copy_of_the_first_schema(self):
        """A copy made by the service's first schema (no instances, no visits) brought back over the present one:
        the restore ends, and the service brings the tables to its own schema."""
        run = [sys.executable, RUN_PY, "--home", HOME, "--db-port", str(DB_PORT), "--port", str(PORT)]
        copy = os.path.join(HOME, "backups", "first-schema.dump")
        proc.stop_service(home)
        try:
            with admin() as c:
                c.execute("ALTER TABLE realms DROP COLUMN instance, DROP COLUMN visits")
                c.execute("ALTER TABLE heroes DROP COLUMN visit")
                c.execute("ALTER TABLE tickets DROP COLUMN visit")
                c.execute("DROP TABLE realm_instances")
                c.execute("UPDATE schema_version SET version = 1")
            subprocess.run(run[:2] + ["backup"] + run[2:] + ["--to", copy], check=True, capture_output=True)
        finally:
            start_service()                                       # the present schema again
        self.r1.restart()
        proc.stop_service(home)
        r = subprocess.run(run[:2] + ["restore", copy] + run[2:], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr[-300:])
        self.assertFalse(home.restore_unfinished())
        reload_keys()
        start_service()
        self.r1.restart()
        p = Client().login("after")
        self.assertTrue(self.r1.join(p, p.hero(1, "Bronwen")) >= 1)


# ------------------------------------------------------------------------------------------------- 9. the IPv4 loopback only
def listening(port):
    if os.name != "nt":
        out = subprocess.run(["ss", "-H", "-ltn"], capture_output=True, text=True, check=True).stdout
        addresses = [line.split()[3].rpartition(":") for line in out.splitlines()]
        return [addr for addr, _, p in addresses if p == str(port)]
    out = subprocess.run(["netstat", "-ano", "-p", "TCP"], capture_output=True, text=True).stdout
    out += subprocess.run(["netstat", "-ano", "-p", "TCPv6"], capture_output=True, text=True).stdout
    found = []
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 4 and parts[0].startswith("TCP") and parts[3] == "LISTENING":
            address, _, p = parts[1].rpartition(":")
            if p == str(port):
                found.append(address)
    return found


class T9OnlyThisMachine(Case):
    def test_nothing_listens_beyond_127_0_0_1(self):
        with self.assertRaises(OSError):
            with service.Server((LOCAL_IPV4, PORT), service.Handler):
                pass
        for port in (PORT, DB_PORT):
            self.assertEqual(listening(port), [LOCAL_IPV4], port)
        others = {a[4][0] for a in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)} - {LOCAL_IPV4}
        for address in others:
            for port in (PORT, DB_PORT):
                with self.assertRaises(OSError, msg=f"{address}:{port}"):
                    socket.create_connection((address, port), timeout=2).close()

    def test_test_logins_off(self):
        other = pg.Home(HOME, DB_PORT)
        other.run = os.path.join(HOME, "run-off")
        try:
            proc.start_service(other, PORT_OFF, test_logins=False)
            a = Client(PORT_OFF).call("/login", kind="test", name="one", key=keys["test_login_key"])
            self.refused(a, "test_logins_off")
            self.assertEqual(listening(PORT_OFF), [LOCAL_IPV4])
        finally:
            proc.stop_service(other)

    def test_from_another_address(self):
        args = service.arguments(["--home", HOME, "--db-port", str(DB_PORT), "--test-logins"])
        app = service.App(service.Config(args))
        body = {"kind": "test", "name": "one", "key": keys["test_login_key"]}
        self.assertIn("session", app.handle("/login", dict(body), LOCAL_IPV4))
        for address in (str(IPv4Address(0xc0a80114)), str(IPv4Address(0x0a000005)), "::1"):
            with self.assertRaises(service.Refused) as r:
                app.handle("/login", dict(body), address)
            self.assertEqual(r.exception.why, "login_refused")
            with self.assertRaises(service.Refused) as r:
                app.handle("/realm/beat", {"realm": 1, "key": keys["realm_keys"]["1"], "heroes": []}, address)
            self.assertEqual(r.exception.why, "realm_refused")
        for bad in ({**body, "key": "wrong"}, {**body, "kind": "steam"}, {**body, "name": "two words"}):
            with self.assertRaises(service.Refused) as r:
                app.handle("/login", bad, LOCAL_IPV4)
            self.assertEqual(r.exception.why, "login_refused")
        app.drop_connections()

# ------------------------------------------------------------------------------------------------- calls at one moment
def together(*calls):
    """Runs the calls at the same moment, each in its own thread; gives their answers in order."""
    start = threading.Barrier(len(calls))
    out = [None] * len(calls)

    def run(i, f):
        try:
            start.wait(10)
            out[i] = f()
        except BaseException as e:
            out[i] = e
    threads = [threading.Thread(target=run, args=(i, f)) for i, f in enumerate(calls)]
    for t in threads:
        t.start()
    for t in threads:
        t.join(60)
    for a in out:
        if isinstance(a, BaseException):
            raise a
    return out


class U1AtOneMoment(Case):
    """Two calls that touch the same hero, ticket or realm at the same moment: one order or the other, never a
    deadlock (it would answer unavailable) and never both."""

    def test_an_entry_while_the_realm_takes_the_last_ticket(self):
        p = Client().login("racer")
        q = Client()
        q.session = p.session
        hero = p.hero(1, "Bronwen")
        for _ in range(12):
            e = p.enter(hero)
            self.assertTrue(e["ok"], e)
            took, again = together(lambda: self.r1.ticket(e["ticket"]), lambda: q.enter(hero))
            if took["ok"]:                                        # the realm first: the hero is in its world
                self.refused(again, "hero_online")
                self.assertTrue(self.r1.leave(hero, took["record"]["version"], {})["ok"])
            else:                                                 # the entry first: its new ticket ends the last
                self.refused(took, "ticket_unknown")
                self.assertTrue(again["ok"], again)
            time.sleep(0.15)                                      # under 20 calls a second for this session

    def test_a_name_while_the_realm_says_hello(self):
        for i in range(10):
            p = Client().login(f"namer{i}")
            name = "Racer" + chr(97 + i) * 2
            made, hello = together(lambda: p.create(1, name), lambda: self.r1.hello(ai=[name]))
            if made["ok"]:                                        # the hero first: the realm must rename its AI player
                self.assertIn(name, hello["clash"])
            else:                                                 # the realm first: the name is its AI player's
                self.refused(made, "name_taken")
                self.assertEqual(hello["clash"], [])


# ------------------------------------------------------------------------------------------------- the home
class U2TheHome(Case):
    def test_each_caller_file_holds_its_own_key(self):
        for n in range(1, 11):
            with open(home.caller_file(n), encoding="utf-8") as f:
                d = json.load(f)
            self.assertEqual(sorted(d), ["key", "realm"])
            self.assertEqual(d["realm"], n)
            self.assertTrue(d["key"] == keys["realm_keys"][str(n)], f"realm {n}'s file holds another key")
        with open(home.caller_file("test-login"), encoding="utf-8") as f:
            d = json.load(f)
        self.assertEqual(sorted(d), ["test_login_key"])
        self.assertTrue(d["test_login_key"] == keys["test_login_key"], "the test login's file holds another key")
        files = [home.path, home.data, home.keys_file, home.caller_file("test-login")] +             [home.caller_file(n) for n in range(1, 11)]
        for path in files:
            self.assertTrue(pg.rights_are_only_this_users(path), f"{os.path.basename(path)}: another may read it")

    def test_a_caller_file_that_is_not_right_is_written_again(self):
        path = home.caller_file(3)
        with open(path, "w", encoding="utf-8") as f:
            f.write('{"realm": 3, "key": "not its key"}')
        pg.Home(HOME, DB_PORT).keys()                             # the next start's first read of the keys
        with open(path, encoding="utf-8") as f:
            self.assertTrue(json.load(f) == {"realm": 3, "key": keys["realm_keys"]["3"]}, "realm 3's file not mended")
        self.assertTrue(pg.rights_are_only_this_users(path))

    def test_the_environments_pg_settings_are_not_taken(self):
        names = ("PGHOSTADDR", "PGHOST", "PGPORT", "PGUSER", "PGDATABASE", "PGOPTIONS")
        saved = {k: os.environ.get(k) for k in names}
        try:
            os.environ.update(PGHOSTADDR=str(IPv4Address(0x0affff01)), PGHOST=str(IPv4Address(0x0affff01)), PGPORT="1", PGUSER="nobody",
                              PGDATABASE="nothing", PGOPTIONS="-c default_transaction_read_only=on")
            self.assertEqual(home.query("SELECT 1", database="postgres").strip(), "1")
            proc.stop_service(home)                               # started again with these in its environment
            start_service()
            self.assertTrue(Client().login("writer").create(1, "Bronwen")["ok"])      # it can still write
            home.check_identity()
            with psycopg.connect(**home.conninfo()) as c:
                self.assertEqual(c.execute("SELECT current_setting('port')").fetchone()[0], str(DB_PORT))
        finally:
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v

    def test_a_loopback_call_takes_no_proxy(self):
        p = Client().login("proxied")
        names = ("HTTP_PROXY", "http_proxy", "NO_PROXY", "no_proxy")
        saved = {k: os.environ.get(k) for k in names}
        try:
            for k in names:
                os.environ.pop(k, None)
            os.environ["HTTP_PROXY"] = os.environ["http_proxy"] = f"http://{LOCAL_IPV4}:9"   # nothing answers there
            self.assertTrue(p.call("/realms", session=p.session)["ok"])
            self.assertTrue(proc.answers(PORT))
        finally:
            for k, v in saved.items():
                if v is None:
                    os.environ.pop(k, None)
                else:
                    os.environ[k] = v

    def keep_record(self):
        path = proc.pid_file(home)
        with open(path, encoding="utf-8") as f:
            return path, f.read()

    def test_a_pid_used_again_is_not_the_service(self):
        pid = proc._record(home)["pid"]
        self.assertEqual(proc.running_pid(home), pid)
        path, saved = self.keep_record()
        with open(proc.ready_file(home), encoding="utf-8") as f:
            ready_saved = f.read()
        try:
            info, ready = json.loads(saved), json.loads(ready_saved)
            with open(path, "w", encoding="utf-8") as f:                    # the same pids, other processes
                json.dump({**info, "created": info["created"] + 1, "child_created": info["child_created"] + 1}, f)
            with open(proc.ready_file(home), "w", encoding="utf-8") as f:
                json.dump({**ready, "created": ready["created"] + 1, "parent_created": ready["parent_created"] + 1}, f)
            self.assertIsNone(proc.running_pid(home))
            proc.stop_service(home)                               # ends nothing it cannot prove is its own
            self.assertTrue(proc.answers(PORT), "a process that was not proved the service was ended")
        finally:
            with open(path, "w", encoding="utf-8") as f:
                f.write(saved)
            with open(proc.ready_file(home), "w", encoding="utf-8") as f:
                f.write(ready_saved)
        self.assertEqual(proc.running_pid(home), pid)

    def test_a_start_cut_short_still_finds_its_processes(self):
        """A record written before the process was made (the start ended there): the service is found by the ready
        file it wrote, which names its launcher too."""
        path, saved = self.keep_record()
        info = json.loads(saved)
        try:
            with open(path, "w", encoding="utf-8") as f:
                json.dump({"home": info["home"], "port": PORT, "test_logins": True, "starting": True}, f)
            self.assertEqual(proc.running_pid(home), info["pid"])
        finally:
            with open(path, "w", encoding="utf-8") as f:
                f.write(saved)

    def test_a_start_that_fails_leaves_no_process(self):
        proc.stop_service(home)
        try:
            with self.assertRaises(RuntimeError):
                proc.start_service(home, PORT, test_logins=True, extra=EXTRA, wait_s=0)
            time.sleep(4)
            self.assertFalse(proc.answers(PORT), "the process that would hold the port still runs")
            self.assertIsNone(proc.running_pid(home))
            self.assertFalse(os.path.exists(proc.pid_file(home)))
        finally:
            if not proc.answers(PORT):
                start_service()

    def test_a_record_that_cannot_be_read_is_kept(self):
        path, saved = self.keep_record()
        info = json.loads(saved)
        try:
            for bad in (saved[: len(saved) // 2], json.dumps({**info, "created": None}),
                        json.dumps({**info, "home": "C:\\another\\home"})):
                with open(path, "w", encoding="utf-8") as f:
                    f.write(bad)
                with self.assertRaises(proc.Unknown):
                    proc.running_pid(home)
                with self.assertRaises(proc.Unknown):
                    proc.stop_service(home)
                self.assertTrue(os.path.exists(path))
                self.assertTrue(proc.answers(PORT))
        finally:
            with open(path, "w", encoding="utf-8") as f:
                f.write(saved)
        self.assertTrue(proc.running_pid(home))

    def test_the_lock_is_waited_for_a_bounded_time(self):
        held, done = threading.Event(), threading.Event()

        def hold():
            with home.lock():
                held.set()
                done.wait(20)
        t = threading.Thread(target=hold)
        t.start()
        try:
            self.assertTrue(held.wait(20))
            t0 = time.monotonic()
            with self.assertRaises(SystemExit):
                with home.lock(wait_s=1):
                    pass
            self.assertLess(time.monotonic() - t0, 5)
        finally:
            done.set()
            t.join(20)

    def test_a_folder_that_is_not_a_home_is_not_changed(self):
        odd = os.path.join(HOME, "not-a-home")
        os.makedirs(odd)
        open(os.path.join(odd, "a-file.txt"), "w").close()
        with self.assertRaises(SystemExit):
            pg.Home(odd, DB_PORT + 3).keys()
        self.assertFalse(os.path.exists(os.path.join(odd, "keys.json")))
        signs = os.path.join(HOME, "home-signs-only")                 # a home's files, but not the service's mark
        os.makedirs(os.path.join(signs, "data"))
        for name in ("keys.json", "home.lock", os.path.join("data", "PG_VERSION")):
            open(os.path.join(signs, name), "w").close()
        for step in (lambda h: h.keys(), lambda h: h.stop(), lambda h: h.backup()):
            with self.assertRaises(SystemExit):
                step(pg.Home(signs, DB_PORT + 3))
        self.assertEqual(os.path.getsize(os.path.join(signs, "keys.json")), 0)

    def test_a_right_of_another_in_the_home_is_taken_off(self):
        odd = os.path.join(home.logs, "another-may-read.txt")
        with open(odd, "w", encoding="utf-8") as f:
            f.write("x")
        try:
            if os.name == "nt":
                subprocess.run(["icacls", odd, "/grant", "*S-1-1-0:R"], check=True, capture_output=True)
            else:
                os.chmod(odd, 0o644)
            self.assertFalse(pg.tree_is_private(home.path))
            pg.Home(HOME, DB_PORT).keys()                         # the next start's first look at its home
            self.assertTrue(pg.rights_are_only_this_users(odd))
            self.assertTrue(pg.tree_is_private(home.path))
        finally:
            os.remove(odd)

    def test_a_disappearing_database_file_restarts_the_audit(self):
        from unittest.mock import patch
        scratch = pg.Home(os.path.join(HOME, "audit"), DB_PORT)
        scratch.secure()
        temp = os.path.join(scratch.path, "pg_internal.init")
        open(temp, "wb").close()
        actual = pg.system.owner_sid

        def disappear(path):
            if path == temp:
                os.remove(path)
                raise FileNotFoundError
            return actual(path)

        with patch.object(pg.system, "owner_sid", side_effect=disappear):
            scratch.audit()
        self.assertFalse(os.path.exists(temp))
        with patch.object(pg.system, "owner_sid", return_value="another owner"), self.assertRaises(SystemExit):
            pg.Home(scratch.path, DB_PORT).audit()

    def test_a_folder_that_passes_no_right_down_is_mended(self):
        flat = os.path.join(home.logs, "flat")
        os.makedirs(flat)
        try:
            if os.name == "nt":
                subprocess.run(["icacls", flat, "/inheritance:r", "/grant:r", f"{pg.this_user()}:F"], check=True,
                               capture_output=True)
            else:
                os.chmod(flat, 0o755)
            self.assertFalse(pg.private_folder(flat))
            pg.Home(HOME, DB_PORT).keys()                         # the next start's first look at its home
            self.assertTrue(pg.private_folder(flat))
        finally:
            os.rmdir(flat)

    def test_a_junction_in_the_home_stops_everything(self):
        import tempfile
        target = tempfile.mkdtemp(prefix="bs-accounts-elsewhere-", dir=pg.LOCAL)
        link = os.path.join(home.path, "elsewhere")
        if os.name == "nt":
            subprocess.run(["cmd", "/c", "mklink", "/J", link, target], check=True, capture_output=True)
        else:
            os.symlink(target, link)
        try:
            with self.assertRaises(SystemExit):
                pg.Home(HOME, DB_PORT).keys()
            with self.assertRaises(SystemExit):
                pg.Home(HOME, DB_PORT).stop()
            self.assertTrue(home.running())                       # nothing was stopped
        finally:
            (os.rmdir if os.name == "nt" else os.unlink)(link)
            os.rmdir(target)

    def test_a_secret_file_is_private_from_its_first_moment(self):
        path = os.path.join(home.run, f"secret-{secrets.token_hex(4)}.txt")
        try:
            with pg.create_private(path) as f:
                self.assertTrue(pg.rights_are_only_this_users(path))     # before anything is in it
                f.write(b"x")
            with self.assertRaises(OSError):
                pg.create_private(path)                           # never one that is there already
        finally:
            os.remove(path)

    def test_a_copy_goes_only_into_a_private_folder(self):
        import tempfile
        to = os.path.join(tempfile.gettempdir(), f"bs-accounts-copy-{secrets.token_hex(4)}.dump")
        r = subprocess.run([sys.executable, RUN_PY, "backup", "--home", HOME, "--db-port", str(DB_PORT), "--to", to],
                           capture_output=True, text=True)
        self.assertNotEqual(r.returncode, 0)
        self.assertFalse(os.path.exists(to) or os.path.exists(to + ".part"))
        # A copy that fails half-way leaves nothing behind (its pg_dump cannot be found here).
        to = os.path.join(home.backups, "failed.dump")
        real = pg.tool
        pg.tool = lambda name: os.path.join(HOME, "no-such-tool.exe") if name == "pg_dump" else real(name)
        try:
            with self.assertRaises(OSError):
                home.backup(to)
        finally:
            pg.tool = real
        self.assertFalse(os.path.exists(to) or os.path.exists(to + ".part"))

    def test_run_refuses_a_home_or_a_copy_git_would_see(self):
        import tempfile
        # The standalone Ubuntu bundle ships no .git folder. Exercise a real index there too.
        top = os.path.normpath(os.path.join(pg.ROOT, "..", ".."))
        if os.path.exists(os.path.join(top, ".git")):
            visible = os.path.join(pg.ROOT, "a-home-git-would-see")
            r = subprocess.run([sys.executable, RUN_PY, "status", "--home", visible], capture_output=True)
            self.assertEqual(r.returncode, 2)
        with tempfile.TemporaryDirectory(dir=pg.LOCAL) as fixture:
            top = os.path.join(fixture, "checkout")
            subprocess.run(["git", "init", "-q", top], check=True)
            with open(os.path.join(top, ".gitignore"), "w") as f:
                f.write("tracked\n")
            open(os.path.join(top, "tracked"), "w").close()
            subprocess.run(["git", "-C", top, "add", "-f", "tracked"], check=True)
            inside = os.path.join(top, "a-home-git-would-see")
            r = subprocess.run([sys.executable, RUN_PY, "status", "--home", inside, "--db-port", str(DB_PORT + 3),
                                "--port", str(DB_PORT + 4)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 2)
            self.assertFalse(os.path.exists(inside))
            r = subprocess.run([sys.executable, RUN_PY, "backup", "--home", HOME, "--db-port", str(DB_PORT), "--to",
                                inside + ".dump"], capture_output=True, text=True)
            self.assertEqual(r.returncode, 2)
            self.assertFalse(os.path.exists(inside + ".dump"))
            # A file the checkout tracks, though its ignore rules match it: Git's index is asked, so it is refused too.
            tracked = subprocess.run(["git", "-C", top, "ls-files", "-i", "-c", "--exclude-standard"], capture_output=True,
                                     text=True, timeout=300).stdout.split("\n")[0].strip()
            self.assertTrue(tracked)
            r = subprocess.run([sys.executable, RUN_PY, "status", "--home", os.path.join(top, tracked), "--db-port",
                                str(DB_PORT + 3), "--port", str(DB_PORT + 4)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 2)

    def test_init_never_deletes_a_database(self):
        """No mark bs_ready: a database that holds one of its own is left as it is (init stops); one that holds none
        (a first start that ended half-way) is set aside, not deleted, and made again."""
        scratch = pg.Home(os.path.join(HOME, "scratch"), DB_PORT + 3)
        try:
            scratch.init(log=lambda *a: None)
            args = service.arguments(["--home", scratch.path, "--db-port", str(scratch.db_port)])
            service.App(service.Config(args)).drop_connections()  # the service's first start makes its tables
            os.remove(os.path.join(scratch.data, "bs_ready"))
            with self.assertRaises(SystemExit):
                scratch.init(log=lambda *a: None)
            self.assertTrue(scratch.made())
            self.assertTrue(scratch.holds_tables())
            scratch.psql("DROP DATABASE accounts;", database="postgres")   # as if the first start ended before it
            scratch.init(log=lambda *a: None)
            aside = [d for d in os.listdir(scratch.path) if d.startswith("data-unfinished-")]
            self.assertEqual(len(aside), 1)
            self.assertTrue(os.path.exists(os.path.join(scratch.path, aside[0], "PG_VERSION")))
            self.assertTrue(scratch.ready())
        finally:
            if scratch.made():
                scratch.stop("immediate")
            shutil.rmtree(scratch.path, ignore_errors=True)


class MessageHeaders(unittest.TestCase):
    def test_message_id_uses_sender_domain_without_sending(self):
        for sender, domain in ((None, "mail.invalid"), ("owner@letters.example.test", "letters.example.test"),
                               ('"Game, Team @ Home" <owner@send.example.test>', "send.example.test")):
            with self.subTest(domain=domain):
                msg = mail.message("test@example.test", "registered", None, sender)
                self.assertTrue(str(msg["Message-ID"]).endswith("@" + domain + ">"))
                self.assertEqual("From" in msg, sender is not None)
                if sender:
                    self.assertEqual(msg["From"].addresses[0].addr_spec, "owner@" + domain)
        with self.assertRaises(ValueError):
            mail.message("test@example.test", "registered", None, "missing-domain")


class TMail(MailCases, Case):
    pass


class TUpdate(Case):
    def test_admission_can_close_while_a_hero_finishes_writing(self):
        from accounts import maintenance
        p = Client().login("swap")
        a, b = p.hero(1, "Bronwen"), p.hero(1, "Aelisse")
        version = self.r1.join(p, a)
        ticket = p.enter(b)["ticket"]
        with admin() as c:
            self.assertEqual(maintenance.live(c, [1]), {1: self.r1.instance})
            maintenance.drain(c, [1], True)
            self.refused(p.enter(b), "realm_down")
            self.refused(self.r1.ticket(ticket), "ticket_unknown")
            self.assertEqual(maintenance.occupied(c, [1]), 1)
            self.assertTrue(self.r1.leave(a, version, {"hero": {"finished": True}})["ok"])
            self.assertEqual(maintenance.occupied(c, [1]), 0)
            self.r1.restart()
            self.refused(p.enter(b), "realm_down")
            self.assertEqual(record(a)[1], {"hero": {"finished": True}})
            maintenance.drain(c, [1], False)
            self.assertTrue(p.enter(b)["ok"])


if __name__ == "__main__":
    unittest.main()
