"""Public news endpoints and local publication, with no database or real accounts."""
import http.client
import json
import os
from pathlib import Path
import tempfile
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from accounts import news, service


def isolated_app():
    home = Mock()
    home.keys.return_value = {"test_login_key": "", "realm_keys": {}}
    with patch.object(service.App, "db") as db, patch.object(service.auth, "Accounts"), \
            patch.dict(os.environ, BS_ODYCER_HOST="", BS_ODYCER_WORLD_MANIFEST=""):
        db.return_value.__enter__.return_value.execute.return_value.fetchone.return_value = [0]
        return service.App(SimpleNamespace(home=home, max_body=10240, calls_a_second=30))


class NewsTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.draft = Path(directory.name) / "draft.json"
        self.live = Path(directory.name) / "live.json"
        env = patch.dict(os.environ, BS_NEWS_FILE=str(self.live),
                         BS_TERMS_FILE=str(Path(news.__file__).with_name("terms.json")))
        env.start()
        self.addCleanup(env.stop)
        self.data, self.revision, raw = news.read(Path(news.__file__).with_name("news.json"))
        self.live.write_bytes(raw)

    def test_player_http_reload(self):
        with service.Server((service.LOOPBACK, 0), service.Handler) as server:
            server.app, server.players = isolated_app(), True
            worker = threading.Thread(target=server.serve_forever, args=(.02,), daemon=True)
            worker.start()

            def request(language, path="/news"):
                client = http.client.HTTPConnection(*server.server_address, timeout=3)
                try:
                    body = dict(ask=7, language=language)
                    if path == "/terms":
                        body["session"] = ""  # The launch request precedes login.
                    client.request("POST", path, json.dumps(body),
                                   {"X-Real-IP": "127.0.0.1"})
                    response = client.getresponse()
                    self.assertEqual(response.status, 200)
                    return json.loads(response.read())
                finally:
                    client.close()

            try:
                terms = request("fr", "/terms")
                self.assertTrue(terms["ok"])
                self.assertEqual(len(set(self.data["texts"].values())), 11)
                for tag, text in self.data["texts"].items():
                    self.assertEqual(request(tag), dict(ok=True, ask=7, edition=self.data["edition"],
                                                         revision=self.revision, text=text, language=tag))
                self.assertEqual(request("pt_BR")["language"], "pt-BR")
                self.assertEqual(request("fr-CA")["language"], "fr")
                self.assertEqual(request("unknown")["language"], "en")
                self.assertEqual(request("fr", "/news/publish")["why"], "bad_request")
                self.data["texts"]["fr"] = "La route est ouverte."
                self.draft.write_text(json.dumps(self.data), encoding="utf-8")
                _, new = news.publish(self.draft)
                self.assertNotEqual(new, self.revision)
                self.assertEqual(request("fr")["text"], self.data["texts"]["fr"])
                self.assertEqual(request("ja")["revision"], new)
                self.live.write_text("{", encoding="utf-8")
                self.assertEqual(request("fr"), dict(ok=False, ask=7, why="unavailable"))
                self.assertEqual(request("fr", "/terms"), terms)
            finally:
                server.shutdown()
                worker.join()

    def test_incomplete_or_invalid_draft_keeps_last_edition(self):
        texts = self.data["texts"]
        for invalid in [dict(en="Hello"), {**texts, "fr": " "}, {**texts, "it": "\r"},
                        {**texts, "ja": "海" * 5500}, {**texts, "en": "a\n" * 256},
                        {**texts, "ko": None}, {**texts, "other": "?"}]:
            self.draft.write_text(json.dumps(dict(self.data, texts=invalid)), encoding="utf-8")
            with self.assertRaises(ValueError):
                news.publish(self.draft)
        for raw in [b"{}", b"?" * (news.MAX_FILE + 1), b"\xff",
                    b'{"edition":"a",' + self.live.read_bytes()[1:],
                    json.dumps(dict(self.data, edition="bad edition")).encode()]:
            self.draft.write_bytes(raw)
            with self.assertRaises(ValueError):
                news.publish(self.draft)
        with self.assertRaises(ValueError):
            news.publish(self.live)
        self.assertEqual(news.current()["revision"], self.revision)

    def test_replace_failure_cleans_staging_file(self):
        self.draft.write_text(json.dumps(dict(self.data, edition="next")), encoding="utf-8")
        with patch.object(Path, "replace", side_effect=OSError), self.assertRaises(OSError):
            news.publish(self.draft)
        self.assertEqual(news.current()["revision"], self.revision)
        self.assertFalse(list(self.live.parent.glob(".news-*")))
