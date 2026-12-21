"""Fast checks of the server document and two account sessions, without a live database."""
from contextlib import nullcontext
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from accounts import service, terms
from accounts.auth import Refused


class Connection:
    def __init__(self):
        self.accepted = {}

    def execute(self, query, values):
        if "FROM sessions" in query:
            account = {"a": 1, "b": 2, "again": 1}.get(values[1])
            self.row = (account, False, "email", self.accepted.get(account)) if account else None
        elif "UPDATE accounts" in query:
            self.accepted[values[2]] = values[0]
        else:
            assert "FOR UPDATE" in query
        return self

    def fetchone(self):
        return self.row

    def transaction(self):
        return nullcontext()


class Terms(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name, "terms.json")
        env = patch.dict(os.environ, BS_TERMS_FILE=str(self.path))
        env.start()
        self.addCleanup(env.stop)
        self.app = service.App.__new__(service.App)
        self.c = Connection()
        self.app.db = lambda: nullcontext(self.c)
        self.publish()

    def publish(self, edition="1", text="Hello"):
        self.path.write_text(json.dumps(dict(edition=edition, texts=dict(en=text, fr="Bonjour"))), encoding="utf-8")

    def test_bundled_terms_match_all_game_languages(self):
        from accounts import news
        with patch.dict(os.environ, BS_TERMS_FILE=str(Path(terms.__file__).with_name("terms.json"))):
            documents = [terms.current(tag) for tag in news.LANGUAGES]
            self.assertEqual({doc["language"] for doc in documents}, set(news.LANGUAGES))
            self.assertEqual(len({doc["text"] for doc in documents}), len(documents))
            self.assertEqual(len({doc["revision"] for doc in documents}), 1)

    def test_preview_and_language_fallback(self):
        self.assertIn("/terms", service.PLAYER_PATHS)
        self.assertIn("/terms/accept", service.PLAYER_PATHS)
        self.assertEqual(terms.current("fr-CA")["text"], "Bonjour")
        self.assertEqual(terms.current("de")["text"], "Hello")
        self.assertEqual(terms.current("fr")["revision"], terms.current()["revision"])

    def test_no_session_no_consent(self):
        with self.assertRaisesRegex(Refused, "session_unknown"):
            self.app.accept_terms({"revision": terms.current()["revision"]}, None)
        self.assertFalse(self.c.accepted)

    def test_two_accounts_and_reconnect(self):
        body = dict(session="a", revision=terms.current()["revision"])
        for _ in range(2):
            self.app.accept_terms(body, None)
        self.assertEqual(self.app.account_of(self.c, dict(session="again")), 1)
        with self.assertRaisesRegex(Refused, "terms_required"):
            self.app.enter(dict(session="b"), None)

    def test_renewal_and_stale_click(self):
        for edition, text in [("2", "Hello"), ("2", "Updated")]:
            body = dict(session="a", revision=terms.current()["revision"])
            self.app.accept_terms(body, None)
            self.publish(edition, text)
            with self.assertRaisesRegex(Refused, "terms_required"):
                self.app.accept_terms(body, None)
            with self.assertRaisesRegex(Refused, "terms_required"):
                self.app.realms(body, None)

    def test_unavailable_never_accepts(self):
        for bad in ["{", "null", "[]", '{"edition":"x","texts":{"en":""}}']:
            self.path.write_text(bad)
            with self.assertRaisesRegex(Refused, "unavailable"):
                self.app.accept_terms(dict(session="a", revision=""), None)
        self.assertFalse(self.c.accepted)
