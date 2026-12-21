"""Integration cases sharing the same disposable PostgreSQL home as the original contract tests."""
from ipaddress import IPv4Address
from socket import INADDR_LOOPBACK

LOCAL_IPV4 = str(IPv4Address(INADDR_LOOPBACK))

import http.client
import json
import os
import re
import secrets
from email import policy
from email.parser import BytesParser
from pathlib import Path
from unittest.mock import patch

from accounts import auth, limits as L, pg, proc, service
from .smtp_sink import Sink


def player(path, ip=str(IPv4Address(0xc0000201)), *, local=False, **fields):
    from . import test_service as t
    con = http.client.HTTPConnection(LOCAL_IPV4, t.PORT if local else t.PORT_OFF, timeout=20)
    try:
        headers = {"X-Real-IP": ip} if ip is not None else {}
        con.request("POST", path, json.dumps(dict(ask=9, **fields)).encode(), headers)
        response = con.getresponse()
        result = t.Answer(json.loads(response.read()))
        assert result.get("ask") == 9 and response.status == 200, "unexpected account reply"
        return result
    finally:
        con.close()


def address():
    return secrets.token_hex(10) + "@example.test"


def read(data):
    msg = BytesParser(policy=policy.default).parsebytes(data)
    assert msg["Subject"] == "The Broken Sky"
    return msg.get_content()


def digits(text):
    result = re.findall(r"\b[0-9]{6}\b", text)
    assert len(result) == 1, "expected one code"
    return result[0]


class MailCases:
    @classmethod
    def setUpClass(cls):
        from . import test_service as t
        cls.t = t
        cls.home = t.home
        cls.extra = ["--players-port", str(t.PORT_OFF)]
        proc.stop_service(t.home)
        proc.start_service(t.home, t.PORT, True, cls.extra)

    @classmethod
    def tearDownClass(cls):
        proc.stop_service(cls.home)
        cls.t.start_service()

    def setUp(self):
        super().setUp()
        self.email = address()
        self.pw = secrets.token_hex(12)
        self.details = dict(email=self.email, password=self.pw)
        self.box = Path(self.home.path, "outbox")
        self.sent = set(self.box.glob("*.eml"))

    def letter(self):
        now = set(self.box.glob("*.eml"))
        new = now - self.sent
        self.sent = now
        self.assertEqual(len(new), 1)
        path = new.pop()
        self.assertTrue(pg.rights_are_only_this_users(str(path)))
        return read(path.read_bytes())

    def sql(self, query, *params):
        with self.t.admin() as c:
            result = c.execute(query, params)
            if result.description:
                return result.fetchone()

    def registered(self):
        self.assertTrue(player("/register", **self.details)["ok"])
        return digits(self.letter())

    def confirmed(self):
        result = player("/confirm", code=self.registered(), **self.details)
        self.assertTrue(result["ok"])
        return result

    def test_upgrade_from_codes_on_accounts(self):
        # Recreate an upgraded home where both sets of columns exist. Exercise the
        # live SELECT before startup can remove the old columns.
        self.sql("ALTER TABLE accounts ADD COLUMN code_hash text, ADD COLUMN code_sent timestamptz, "
                 "ADD COLUMN mistakes int NOT NULL DEFAULT 0")
        try:
            old_code = self.registered()
            self.sql("UPDATE accounts a SET code_hash=b.code_hash, code_sent=b.code_sent, mistakes=4 "
                     "FROM account_codes b WHERE a.id=b.account")
            self.refused(player("/login", kind="email", **self.details), "email_unconfirmed")
        finally:
            proc.stop_service(self.home)
            # The original home had only accounts, with no separate proof table.
            try:
                self.sql("DROP TABLE account_codes")
            finally:
                proc.start_service(self.home, self.t.PORT, True, self.extra)
        self.assertEqual(self.sql("SELECT count(*) FROM information_schema.columns "
                                  "WHERE table_schema='public' AND table_name='accounts' "
                                  "AND column_name IN ('code_hash','code_sent','mistakes')"), (0,))
        self.refused(player("/confirm", code=old_code, **self.details), "code_invalid")
        self.assertTrue(player("/resend", email=self.email)["ok"])
        self.assertTrue(player("/confirm", code=digits(self.letter()), **self.details)["ok"])
        self.assertTrue(player("/login", kind="email", **self.details)["ok"])
        self.assertTrue(player("/register", email=address(), password=self.pw)["ok"])

    def test_players_port_cannot_reach_local_calls(self):
        self.assertEqual(self.t.listening(self.t.PORT_OFF), [LOCAL_IPV4])
        test = dict(kind="test", name="keeper", key=self.t.keys["test_login_key"])
        self.assertTrue(player("/login", local=True, **test)["ok"])
        self.refused(player("/login", ip=LOCAL_IPV4, **test), "login_refused")
        realm = dict(realm=1, key=self.t.keys["realm_keys"]["1"], instance=self.r1.instance, heroes=[], upto=0)
        self.assertTrue(player("/realm/beat", local=True, **realm)["ok"])
        for path in service.ROUTE_NAMES:
            if path.startswith("/realm/"):
                self.refused(player(path, ip=LOCAL_IPV4, **realm), "bad_request")
        for ip in (None, "bad", f"{IPv4Address(0xc0000201)}, {IPv4Address(0xc0000202)}", "fe80::1%2"):
            self.refused(player("/register", ip, **self.details), "bad_request")
        self.refused(player("/login", kind="steam"), "login_refused")
        session = self.confirmed()["session"]
        self.refused(player("/realms", session=session), "terms_required")
        document = player("/terms", language="fr")
        self.refused(player("/terms/accept", session=session, revision="stale"), "terms_required")
        self.assertTrue(player("/terms/accept", session=session, revision=document["revision"])["ok"])
        self.assertTrue(player("/realms", session=session)["ok"])
        self.assertTrue(player("/logout", session=session)["ok"])
        self.refused(player("/realms", session=session), "session_unknown")

    def test_address_password_hash_and_privacy(self):
        for email in (None, 42, "", "plain", "@example.test", "a@@example.test", "a b@example.test",
                      "a@example.test\nBcc:other@example.test", "a" * 242 + "@example.test"):
            self.refused(player("/register", email=email, password=self.pw), "email_invalid")
        self.assertEqual(len(auth.email_key("a" * 241 + "@example.test")), 254)
        for password in (None, 8, secrets.token_hex(4)[:-1], secrets.token_hex(65)[:-1]):
            self.refused(player("/register", email=self.email, password=password), "password_invalid")
        self.pw = secrets.token_hex(3) + " \N{SNOWMAN}"
        self.details.update(password=self.pw)
        register = player("/register", email=" " + self.email.upper() + "\t", password=self.pw)
        code = digits(self.letter())
        wrong = secrets.token_hex(12)
        refused = player("/login", email=self.email, password=wrong, kind="email")
        self.refused(refused, "login_refused")
        self.assertEqual(refused, player("/login", email=address(), password=wrong, kind="email"))
        self.refused(player("/login", **self.details, kind="email"), "email_unconfirmed")
        other = address()
        self.assertEqual(register, player("/register", email=other, password=self.pw))
        self.letter()
        saved, hashed = self.sql("SELECT password_hash,account_codes.code_hash FROM accounts JOIN account_codes ON account=id "
                                 "WHERE login=%s", self.email)
        second, = self.sql("SELECT password_hash FROM accounts WHERE login=%s", other)
        self.assertTrue(saved.startswith("scrypt$") and saved != second and self.pw not in saved)
        self.assertTrue(len(hashed) == 64 and hashed != code)
        self.assertTrue(auth.matches(self.pw.encode(), saved))
        self.refused(player("/confirm", email=self.email, password=wrong, code=code), "code_invalid")
        session = player("/confirm", code=code, **self.details)["session"]
        self.assertEqual(register, player("/register", email=self.email, password=wrong))
        self.assertIn("already confirmed", self.letter())
        self.assertEqual(register, player("/resend", email=address()))
        self.assertIn("no matching", self.letter())
        self.assertEqual(self.sql("SELECT count(*) FROM accounts WHERE login=%s", self.email), (1,))
        self.assertTrue(player("/login", **self.details, kind="email")["ok"])
        self.refused(player("/login", email=self.email, password=wrong, kind="email"), "login_refused")
        for f in Path(self.home.logs).glob("*"):
            text = f.read_bytes()
            for private in (self.email, self.pw, session, wrong, self.t.keys["code_key"]):
                self.assertFalse(private.encode() in text, "private data in a log")
            self.assertFalse(re.search(rb"(?<!\d)" + code.encode() + rb"(?!\d)", text), "code in a log")

    def test_replaced_expired_exhausted_and_simultaneous_codes(self):
        first = self.registered()

        def again():
            self.assertTrue(player("/resend", email=self.email)["ok"])
            return digits(self.letter())

        def confirm(code):
            return player("/confirm", code=code, **self.details)

        second = again()
        self.refused(confirm(first), "code_invalid")
        self.sql("UPDATE account_codes SET code_sent=now()-interval '15 minutes'")
        self.refused(confirm(second), "code_invalid")
        third = again()
        wrong = f"{(int(third)+1)%1000000:06d}"
        for _ in range(5):
            self.refused(confirm(wrong), "code_invalid")
        self.assertEqual(self.sql("SELECT mistakes, code_hash IS NULL FROM account_codes"), (5, True))
        self.refused(confirm(third), "code_invalid")
        fourth = again()
        self.refused(confirm(int(fourth)), "code_invalid")
        replies = self.t.together(lambda: confirm(fourth), lambda: confirm(fourth))
        self.assertEqual(sum(r["ok"] for r in replies), 1)
        self.refused(confirm(fourth), "code_invalid")

    def test_reset_and_idle_sessions(self):
        account = self.confirmed()
        self.assertTrue(player("/terms/accept", session=account["session"], revision=player("/terms")["revision"])["ok"])
        login = player("/login", **self.details, kind="email")
        self.assertEqual(account["account"], login["account"])
        self.sql("UPDATE sessions SET last_used=now()-interval '23 hours'")
        self.assertTrue(player("/realms", session=account["session"])["ok"])
        self.sql("UPDATE sessions SET last_used=last_used-interval '2 hours'")
        self.refused(player("/realms", session=login["session"]), "session_unknown")
        self.assertTrue(player("/realms", session=account["session"])["ok"])
        other = player("/login", kind="email", **self.details)
        ask = player("/reset/request", email=address())
        self.assertIn("no matching", self.letter())
        self.assertEqual(ask, player("/reset/request", email=self.email))
        first = digits(self.letter())
        self.assertEqual(ask, player("/reset/request", email=self.email))
        code = digits(self.letter())
        self.refused(player("/confirm", code=code, **self.details), "code_invalid")
        new = dict(email=self.email, password=secrets.token_hex(64))
        self.refused(player("/reset", code=first, **new), "code_invalid")
        self.assertEqual(player("/reset", code=code, **new), {"ok": True, "ask": 9})
        self.refused(player("/reset", code=code, **new), "code_invalid")
        for reply in (account, other):
            self.refused(player("/realms", session=reply["session"]), "session_unknown")
        self.refused(player("/login", kind="email", **self.details), "login_refused")
        self.assertEqual(player("/login", kind="email", **new)["account"], account["account"])

    def test_mail_windows_shared_and_persistent(self):
        self.registered()
        for i in range(1, L.MAIL_DAY):
            if i % L.MAIL_HOUR == 0:
                blocked = player("/resend", email=self.email)
                self.refused(blocked, "too_fast")
                self.assertTrue(0 < blocked["retry_after"] <= 3600)
                self.sql("UPDATE auth_events SET made=made-interval '61 minutes'")
            self.assertTrue(player("/reset/request", email=self.email)["ok"])
        proc.stop_service(self.home)
        proc.start_service(self.home, self.t.PORT, True, self.extra)
        blocked = player("/register", **self.details)
        self.refused(blocked, "too_fast")
        self.assertTrue(3600 < blocked["retry_after"] <= 86400)
        self.assertEqual(len(list(self.box.glob("*.eml"))) - len(self.sent), L.MAIL_DAY - 1)
        self.sql("UPDATE auth_events SET made=made-interval '1 day'")
        self.assertTrue(player("/resend", email=self.email)["ok"])

    def test_limits_by_account_and_by_proxy_peer(self):
        self.confirmed()
        wrong = secrets.token_hex(12)

        def attempt(email, ip, local=False):
            return player("/login", ip, local=local, email=email, password=wrong, kind="email")

        for i in range(L.FAIL_ACCOUNT):
            self.refused(attempt(self.email, f"192.0.2.{i+1}"), "login_refused")
        blocked = attempt(self.email.upper(), str(IPv4Address(0xc0000263)))
        self.refused(blocked, "too_fast")
        self.assertTrue(0 < blocked["retry_after"] <= L.FAIL_WINDOW)
        self.sql("UPDATE auth_events SET made=made-interval '16 minutes'")
        self.assertTrue(player("/login", kind="email", **self.details)["ok"])
        for local in (False, True):
            self.sql("TRUNCATE auth_events")
            ip = str(IPv4Address(0xc0000201)) if local else "2001:db8::1"
            self.refused(attempt(address(), ip, local), "login_refused")
            # Bring the peer one short of its budget without another eighteen scrypt jobs.
            self.sql("INSERT INTO auth_events(action,subject,source) SELECT action,subject,source "
                     "FROM auth_events CROSS JOIN generate_series(1,%s)", L.FAIL_IP - 2)
            self.refused(attempt(address(), str(IPv4Address(0xc0000202)) if local else ip, local), "login_refused")
            self.refused(attempt(address(), "2001:db8::01", local), "too_fast")
            self.refused(attempt(address(), str(IPv4Address(0xc000022d))), "login_refused")

    def test_leading_zero_and_smtp_tls_and_rollback(self):
        path = Path(self.home.path, "mail.json")

        def start(cfg):
            path.unlink()
            pg.write_private(str(path), json.dumps(cfg))
            self.assertTrue(pg.rights_are_only_this_users(str(path)))
            args = service.arguments(["--home", self.home.path, "--db-port", str(self.home.db_port)])
            app = service.App(service.Config(args))
            self.addCleanup(app.drop_connections)
            return app

        ip = LOCAL_IPV4
        with Sink(self.home.run) as sink:
            try:
                untrusted = start({k: v for k, v in sink.cfg.items() if k != "ca_file"})
                with self.assertRaises(auth.Refused) as denied:
                    untrusted.handle("/register", self.details, ip)
                self.assertEqual(denied.exception.why, "mail_failed")
                self.assertEqual(len(sink.messages), 0)
                app = start(sink.cfg)
                sink.fail = True
                with self.assertRaises(auth.Refused) as denied:
                    app.handle("/register", self.details, ip)
                self.assertEqual(denied.exception.why, "mail_failed")
                self.assertEqual(self.sql("SELECT count(*) FROM accounts"), (0,))
                self.assertEqual(self.sql("SELECT count(*) FROM auth_events"), (0,))
                sink.fail = False
                with patch.object(auth.secrets, "randbelow", return_value=secrets.randbelow(10000)):
                    app.handle("/register", self.details, ip)
                code = digits(read(sink.messages.pop()))
                self.assertTrue(code.startswith("0"))
                sink.fail = True
                with self.assertRaises(auth.Refused):
                    app.handle("/register", dict(self.details, password=secrets.token_hex(10)), ip)
                self.assertIn("session", app.handle("/confirm", dict(self.details, code=code), ip))
                sink.fail, sink.implicit = False, True
                start(dict(sink.cfg, tls="implicit")).handle("/reset/request", {"email": self.email}, ip)
                self.assertIn("reset", read(sink.messages.pop()))
            finally:
                path.unlink()
                pg.write_private(str(path), json.dumps({"mode": "folder"}))
