"""Exercise the same CLI and file boundaries as an operator, with disposable databases."""
import json
import sqlite3
import subprocess
import sys
import tempfile
import unittest
from contextlib import closing
from pathlib import Path

HERE = Path(__file__).resolve().parent
SAMPLE = HERE / "compact.json"
KEY = "compact-tracker"


class Registry(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.db = self.root / "instance.sqlite"
        self.data = json.loads(SAMPLE.read_text(encoding="utf-8"))

    def cli(self, *args, error=None):
        result = subprocess.run([sys.executable, "-I", "-B", HERE / "manage.py",
                                 "--db", self.db, *args], capture_output=True, text=True, timeout=10)
        if error:
            self.assertEqual(result.returncode, 1, result)
            self.assertIn(error, result.stderr)
            self.assertNotIn("Traceback", result.stderr)
            self.assertEqual(result.stdout, "")
        else:
            self.assertEqual(result.returncode, 0, result.stderr)
            return json.loads(result.stdout)

    def package(self, **changes):
        path = self.root / "package.json"
        path.write_text(json.dumps(self.data | changes), encoding="utf-8")
        return path


class Lifecycle(Registry):
    def test_host_environment(self):
        blank = {"BS_TRACKER_LAYOUT": ""}
        self.cli("install", SAMPLE)
        self.assertEqual(self.cli("environment"), blank)
        self.cli("enable", KEY)
        self.assertEqual(self.cli("environment"), {"BS_TRACKER_LAYOUT": "1:3:2"})
        self.cli("update", self.package(version="1.1.0", settings={"max_quests": 2, "gap": 12}))
        self.assertEqual(self.cli("environment"), {"BS_TRACKER_LAYOUT": "1:2:12"})
        self.cli("rollback", KEY)
        self.assertEqual(self.cli("environment"), {"BS_TRACKER_LAYOUT": "1:3:2"})
        self.cli("disable", KEY)
        self.assertEqual(self.cli("environment"), blank)
        self.cli("uninstall", KEY)
        self.assertEqual(self.cli("environment"), blank)

    def test_operator(self):
        self.cli("install", SAMPLE)
        empty = {"api": "1.0.0", "active": {}}
        self.assertEqual(self.cli("config"), empty)
        self.cli("enable", KEY)
        initial = self.cli("config")
        self.assertEqual(initial["active"], {"quest-tracker": {
            "id": KEY, "version": "1.0.0", "settings": self.data["settings"]}})
        new = self.package(version="1.10.0", settings={"max_quests": 2, "gap": 0})
        self.cli("update", new)
        new.unlink()
        self.assertEqual(self.cli("list"), [{"id": KEY, "enabled": True,
                         "version": "1.10.0", "rollback": "1.0.0"}])
        self.assertEqual(self.cli("config")["active"]["quest-tracker"]["settings"]["gap"], 0)
        self.cli("rollback", KEY)
        self.assertEqual(self.cli("config"), initial)
        self.cli("rollback", KEY, error="no previous")
        self.cli("disable", KEY)
        self.cli("update", self.package(version="2.0.0"))
        self.assertEqual(self.cli("config"), empty)
        self.cli("enable", KEY)
        self.cli("uninstall", KEY)
        self.assertEqual(self.cli("config"), empty)
        self.assertEqual(self.cli("list"), [])

    def test_instance_isolation(self):
        self.cli("install", SAMPLE)
        self.cli("enable", KEY)
        self.db = self.root / "other.sqlite"
        self.assertEqual(self.cli("list"), [])
        self.cli("enable", KEY, error="not installed")


class Validation(Registry):
    def test_rejected_updates_preserve_active_and_backup(self):
        self.cli("install", SAMPLE)
        self.cli("enable", KEY)
        self.cli("update", self.package(version="1.10.0"))
        before = self.cli("config"), self.cli("list")
        for change, message in [
            ({"version": "1.9.0"}, "newer"), ({"version": "1.10.0"}, "newer"),
            ({"id": "../demo"}, "ID"), ({"id": "other"}, "not installed"),
            ({"api": ">=0.1.0 <1.0.0"}, "incompatible"),
            ({"api": ">=1.0.1 <2.0.0"}, "incompatible"),
            ({"version": "2.00.0"}, "numeric"), ({"slot": "server"}, "unsupported"),
            ({"settings": {"max_quests": True, "gap": 0}}, "integer"),
            ({"settings": {"max_quests": 6, "gap": 1}}, "integer"),
            ({"settings": {"max_quests": 2, "gap": -1}}, "integer"),
            ({"script": "unused"}, "unknown"), ({"author": ""}, "author"),
        ]:
            with self.subTest(change=change):
                self.cli("update", self.package(**({"version": "2.0.0"} | change)), error=message)
        self.assertEqual((self.cli("config"), self.cli("list")), before)

    def test_duplicate_and_conflict(self):
        self.cli("install", SAMPLE)
        self.cli("install", SAMPLE, error="already installed")
        self.cli("install", self.package(id="other"))
        self.cli("enable", KEY)
        self.cli("enable", "other", error="disable compact-tracker first")
        self.assertEqual(self.cli("config")["active"]["quest-tracker"]["id"], KEY)
        self.cli("disable", KEY)
        self.cli("enable", "other")
        self.assertEqual(self.cli("config")["active"]["quest-tracker"]["id"], "other")

    def test_bad_files(self):
        path = self.root / "bad.json"
        for raw, message in [(b'{"id":1,"id":2}', "duplicate"), (b" " * 16385, "16 KiB"),
                             (b"{", "Expecting"), (b"[]", "manifest")]:
            path.write_bytes(raw)
            self.cli("install", path, error=message)
        self.assertFalse(self.db.exists())

    def test_unrelated_database(self):
        with closing(sqlite3.connect(self.db)) as db:
            db.execute("CREATE TABLE unrelated (id INTEGER)")
        original = self.db.read_bytes()
        self.cli("install", SAMPLE, error="dedicated")
        self.assertEqual(self.db.read_bytes(), original)
