"""Mail accounts. Serialize decisions about an address, including failed tries, in PostgreSQL."""
import hashlib
import hmac
import re
import secrets
import threading

from . import limits as L
from .mail import Mailer

MAIL_PATHS = ("/register", "/resend", "/reset/request")
PATHS = MAIL_PATHS + ("/confirm", "/reset")

SCHEMA = """
ALTER TABLE accounts ADD COLUMN IF NOT EXISTS password_hash text;
ALTER TABLE accounts ADD COLUMN IF NOT EXISTS confirmed boolean NOT NULL DEFAULT false;
CREATE TABLE IF NOT EXISTS account_codes (
  account bigint PRIMARY KEY, code_hash text, code_sent timestamptz NOT NULL DEFAULT clock_timestamp(),
  mistakes int NOT NULL DEFAULT 0
);
-- The first mail schema kept short-lived proofs on the account itself. They must never
-- enter a new backup. A pending player can ask for a fresh code after the upgrade.
ALTER TABLE accounts DROP COLUMN IF EXISTS code_hash,
                     DROP COLUMN IF EXISTS code_sent,
                     DROP COLUMN IF EXISTS mistakes;
ALTER TABLE sessions ADD COLUMN IF NOT EXISTS last_used timestamptz;
UPDATE sessions SET last_used = created WHERE last_used IS NULL;
ALTER TABLE sessions ALTER COLUMN last_used SET DEFAULT clock_timestamp();
CREATE INDEX IF NOT EXISTS session_age ON sessions(last_used);
CREATE TABLE IF NOT EXISTS auth_events (
  action text NOT NULL, subject bytea NOT NULL, source bytea NOT NULL,
  made timestamptz NOT NULL DEFAULT clock_timestamp()
);
CREATE INDEX IF NOT EXISTS events_subject ON auth_events(action, subject, made);
CREATE INDEX IF NOT EXISTS events_source ON auth_events(action, source, made);
CREATE INDEX IF NOT EXISTS events_age ON auth_events(made);
"""


class Refused(Exception):
    """A contract refusal. No request data in the exception message."""

    def __init__(self, why, **more):
        super().__init__(why)
        self.why = why
        self.more = more


def email_key(value):
    if isinstance(value, str) and len(value.strip()) <= L.EMAIL_MAX:
        email = value.strip().casefold()
        local, _, domain = email.partition("@")
        if (len(email) <= L.EMAIL_MAX and local and "." in domain
                and not local.startswith(".") and not local.endswith(".") and ".." not in local
                and all(ch.isalnum() or ch in ".!#$%&'*+/=?^_\x60{|}~-" for ch in local)
                and all(part and part[0] != "-" and part[-1] != "-" and part.replace("-", "").isalnum()
                        for part in domain.split("."))):
            return email
    raise Refused("email_invalid")


def derive(password, salt, n, r, p):
    return hashlib.scrypt(password, salt=salt, n=n, r=r, p=p, maxmem=160 << 20, dklen=32)


def encode(password):
    salt = secrets.token_bytes(16)
    n, r, p = L.SCRYPT
    return "$".join(("scrypt", str(n), str(r), str(p), salt.hex(), derive(password, salt, n, r, p).hex()))


def matches(password, encoded):
    # Unknown addresses do the same work as an incorrect password.
    if encoded:
        algorithm, n, r, p, salt, expected = encoded.split("$")
        if algorithm != "scrypt":
            raise ValueError("unknown password format")
        actual = derive(password, bytes.fromhex(salt), int(n), int(r), int(p))
        return hmac.compare_digest(actual, bytes.fromhex(expected))
    hmac.compare_digest(derive(password, secrets.token_bytes(16), *L.SCRYPT), bytes(32))
    return False


def session(c, account):
    token = secrets.token_urlsafe(24)
    c.execute("INSERT INTO sessions (token, account) VALUES (%s, %s)", (token, account))
    return {"session": token, "account": account}


def throttle(c, action, subject, source, windows):
    """The Nth newest event for each budget leaves that window at the first available slot."""
    wait = 0
    for by_peer, maximum, seconds in windows:
        column, key = ("source", source) if by_peer else ("subject", subject)
        row = c.execute(f"""
            SELECT ceil(extract(epoch FROM made + make_interval(secs => %s) - clock_timestamp()))::int
            FROM auth_events WHERE action=%s AND {column}=%s
            ORDER BY made DESC LIMIT 1 OFFSET %s
        """, (seconds, action, key, maximum - 1)).fetchone()
        if row:
            wait = max(wait, row[0])
    if wait:
        raise Refused("too_fast", retry_after=wait)


def prepare_attempt(c, source, subject):
    for namespace, key in enumerate((source, subject)):
        c.execute("SELECT pg_advisory_xact_lock(%s::int, %s::int)",
                  (namespace, int.from_bytes(key[:4], "big", signed=True)))
    c.execute("DELETE FROM auth_events WHERE made <= now() - interval '1 day'")
    c.execute("DELETE FROM sessions WHERE last_used <= now() - make_interval(secs => %s)",
              (L.IDLE_SECONDS,))


def record(c, action, subject, source):
    c.execute("INSERT INTO auth_events(action, subject, source) VALUES (%s,%s,%s)", (action, subject, source))


class Accounts:
    def __init__(self, home, db):
        self.db = db
        self.secret = home.keys()["code_key"].encode()
        self.mailer = Mailer(home)
        self.slots = threading.BoundedSemaphore(L.AUTH_WORKERS)

    def digest(self, kind, value):
        return hmac.digest(self.secret, (kind + "\0" + value).encode(), "sha256")

    def handle(self, path, body, ip):
        email = email_key(body.get("email"))
        password = body.get("password")
        if path not in ("/resend", "/reset/request"):
            if not isinstance(password, str) or not L.PASSWORD_MIN <= len(password) <= L.PASSWORD_MAX:
                raise Refused("password_invalid")
            try:
                password = password.encode("utf-8")
            except UnicodeError:
                raise Refused("password_invalid") from None
        if not self.slots.acquire(blocking=False):
            raise Refused("too_fast", retry_after=1)
        try:
            subject, source = self.digest("email", email), self.digest("ip", ip)
            with self.db() as c, c.transaction():
                # IP then email, in disjoint namespaces, even before the first registration.
                prepare_attempt(c, source, subject)
                row = c.execute("""
                    SELECT accounts.id, accounts.password_hash, accounts.confirmed,
                           account_codes.code_hash, account_codes.mistakes,
                           account_codes.code_sent > clock_timestamp() - make_interval(secs => %s)
                    FROM accounts LEFT JOIN account_codes ON account_codes.account=accounts.id
                    WHERE kind='email' AND login=%s FOR UPDATE OF accounts
                """, (L.CODE_SECONDS, email)).fetchone()
                if path in MAIL_PATHS:
                    self.send(c, path, email, password, row, subject, source)
                    return {}
                if path == "/login":
                    result = self.login(c, row, password, subject, source)
                else:
                    result = self.redeem(c, row, email, password, body.get("code"), path == "/reset")
            # Wrong attempts must commit before the HTTP layer sees the refusal.
            if isinstance(result, str):
                raise Refused(result)
            return result
        finally:
            self.slots.release()

    def odycer_login(self, provider, body, ip, gateway=None):
        name, password = body.get("username"), body.get("password")
        if (provider is None or not isinstance(name, str) or not name.isascii()
                or not 3 <= len(name) <= 32 or not isinstance(password, str)):
            raise Refused("login_refused")
        try:
            password = password.encode("utf-8")
        except UnicodeError:
            raise Refused("login_refused") from None
        if not 6 <= len(password) <= 128:
            raise Refused("login_refused")
        if not self.slots.acquire(blocking=False):
            raise Refused("too_fast", retry_after=1)
        try:
            subject, source = self.digest("odycer", name.lower()), self.digest("ip", ip)
            # Reserve an attempt before network I/O. Never hold a DB lock across TLS.
            with self.db() as c, c.transaction():
                prepare_attempt(c, source, subject)
                throttle(c, "odycer", subject, source, L.LOGIN_WINDOWS)
                made = c.execute("INSERT INTO auth_events(action, subject, source) "
                                 "VALUES ('odycer', %s, %s) RETURNING made", (subject, source)).fetchone()[0]
            try:
                if gateway is not None:
                    result = gateway.login(name, body["password"])
                    try:
                        with self.db() as c:
                            c.execute("DELETE FROM auth_events WHERE action='odycer' AND subject=%s AND source=%s AND made=%s",
                                      (subject, source, made))
                    except Exception:
                        gateway.remove(result["session"])
                        raise
                    return result
                player = provider.authenticate(name.encode("ascii"), password)
            except PermissionError:
                raise Refused("login_refused") from None
            except OSError:
                raise Refused("odycer_unavailable") from None
            if not player:
                raise Refused("login_refused")
            with self.db() as c, c.transaction():
                c.execute("DELETE FROM auth_events WHERE action='odycer' AND subject=%s AND source=%s AND made=%s",
                          (subject, source, made))
                account = c.execute(
                    "INSERT INTO accounts (kind, login) VALUES ('odycer', %s) ON CONFLICT (kind, login) "
                    "DO UPDATE SET login = EXCLUDED.login RETURNING id",
                    (f"{provider.issuer}:{player}",)).fetchone()[0]
                return session(c, account)
        finally:
            self.slots.release()

    def login(self, c, row, password, subject, source):
        throttle(c, "wrong", subject, source, L.LOGIN_WINDOWS)
        if not matches(password, row[1] if row else None):
            record(c, "wrong", subject, source)
            return "login_refused"
        if not row[2]:
            return "email_unconfirmed"
        return session(c, row[0])

    def send(self, c, path, email, password, row, subject, source):
        throttle(c, "mail", subject, source, L.MAIL_WINDOWS)
        confirmed = row and row[2]
        purpose = "unavailable"
        code = None
        if path == "/register":
            encoded = encode(password)  # Same work if this address has already been confirmed.
            if not confirmed:
                c.execute("""
                    INSERT INTO accounts(kind, login, password_hash) VALUES ('email', %s, %s)
                    ON CONFLICT (kind, login) DO UPDATE SET password_hash = EXCLUDED.password_hash
                    WHERE NOT accounts.confirmed
                """, (email, encoded))
        if path == "/reset/request":
            if confirmed:
                purpose = "reset"
        elif confirmed:
            purpose = "registered"
        elif row or path == "/register":
            purpose = "confirm"
        if purpose in ("confirm", "reset"):
            while True:
                code = f"{secrets.randbelow(1000000):06d}"
                digest = self.digest(purpose, email + "\0" + code).hex()
                if not row or not row[3] or not hmac.compare_digest(row[3], digest):
                    break
            c.execute("""INSERT INTO account_codes(account, code_hash)
                         SELECT id, %s FROM accounts WHERE kind='email' AND login=%s
                         ON CONFLICT (account) DO UPDATE SET code_hash=EXCLUDED.code_hash,
                         code_sent=clock_timestamp(), mistakes=0""", (digest, email))
        record(c, "mail", subject, source)
        try:
            self.mailer.send(email, purpose, code)
        except Exception:
            # Roll back the mail budget, pending password and replacement code together.
            raise Refused("mail_failed") from None

    def redeem(self, c, row, email, password, code, reset):
        new_hash = encode(password) if reset else None
        proof = reset or matches(password, row[1] if row else None)
        valid = isinstance(code, str) and re.fullmatch("[0-9]{6}", code)
        purpose = "reset" if reset else "confirm"
        actual = self.digest(purpose, email + "\0" + (code if valid else "")).hex()
        same = hmac.compare_digest(actual, row[3] if row and row[3] else "0" * 64)
        if not row or row[2] != reset or not row[3] or not row[5] or row[4] >= L.CODE_ATTEMPTS:
            return "code_invalid"
        if not (valid and same and proof):
            c.execute("""UPDATE account_codes SET mistakes=mistakes+1,
                         code_hash=CASE WHEN mistakes+1 >= %s THEN NULL ELSE code_hash END WHERE account=%s""",
                      (L.CODE_ATTEMPTS, row[0]))
            return "code_invalid"
        account = row[0]
        c.execute("DELETE FROM account_codes WHERE account=%s", (account,))
        c.execute("""UPDATE accounts SET confirmed=true,
                     password_hash=coalesce(%s, password_hash) WHERE id=%s""", (new_hash, account))
        if reset:
            c.execute("DELETE FROM sessions WHERE account=%s", (account,))
            c.execute("DELETE FROM tickets WHERE account=%s AND used IS NULL", (account,))
            c.execute("DELETE FROM auth_events WHERE action='wrong' AND subject=%s", (self.digest("email", email),))
            return {}
        return session(c, account)
