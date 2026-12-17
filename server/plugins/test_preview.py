"""Profile planning against disposable files, with no Unreal or live server."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import preview


HERE = Path(__file__).resolve().parent
KEY = "compact-tracker"
VERSION = "1.0.0"


def entry(**requires):
    return {"file": "sample.json", "sha256": "", "requires": requires, "optional": {}}


class Dependencies(unittest.TestCase):
    def test_explicit_order(self):
        catalog = {"a": {VERSION: entry(b=VERSION)}, "b": {VERSION: entry()}}
        _, order, warnings = preview.resolve(catalog, {"a": VERSION, "b": VERSION})
        self.assertEqual(order, ["b", "a"])
        self.assertEqual(warnings, [])

    def test_missing_and_wrong_version(self):
        catalog = {"a": {VERSION: entry(b=VERSION)}}
        for profile in ({"a": VERSION}, {"a": VERSION, "b": "1.1.0"}):
            with self.assertRaisesRegex(ValueError, "a -> b: expected"):
                preview.resolve(catalog, profile)

    def test_optional_dependency_is_not_installed(self):
        row = entry()
        row["optional"] = {"b": VERSION}
        _, order, warnings = preview.resolve({"a": {VERSION: row}}, {"a": VERSION})
        self.assertEqual(order, ["a"])
        self.assertIn("missing", warnings[0])

    def test_cycle(self):
        catalog = {"a": {VERSION: entry(b=VERSION)}, "b": {VERSION: entry(a=VERSION)}}
        with self.assertRaisesRegex(ValueError, "a -> b -> a"):
            preview.resolve(catalog, {"a": VERSION, "b": VERSION})


class Profile(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.catalog = self.root / "catalog.json"
        self.db = self.root / "demo #1.sqlite"
        self.sample = preview.document(HERE / "compact.json")
        self.add(KEY, VERSION)

    def add(self, key, version):
        path = self.root / f"{key}-{version}.json"
        data = json.dumps(self.sample | {"id": key, "version": version}).encode()
        path.write_bytes(data)
        catalog = preview.document(self.catalog) if self.catalog.exists() else {}
        catalog.setdefault(key, {})[version] = entry() | {
            "file": path.name, "sha256": preview.digest(data)}
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        return path

    def change(self, command, argument):
        subprocess.run([sys.executable, "-I", "-B", HERE / "manage.py", "--db", self.db,
                        command, argument], check=True, capture_output=True)

    def test_cli_and_no_database_creation(self):
        cmd = [sys.executable, "-I", "-B", HERE / "preview.py", HERE / "catalog.json",
               HERE / "profile.json"]
        result = subprocess.run(cmd, capture_output=True, check=True)
        self.assertEqual([x["action"] for x in json.loads(result.stdout)["changes"]],
                         ["install", "enable"])
        result = subprocess.run(cmd + ["--db", self.db], capture_output=True)
        self.assertEqual(result.returncode, 1)
        self.assertIn("blocked", json.loads(result.stderr))
        self.assertFalse(self.db.exists())

    def test_authority_and_unapproved_release(self):
        with self.assertRaisesRegex(ValueError, "authority"):
            preview.preview(self.catalog, {KEY: VERSION}, authority="uo")
        with self.assertRaisesRegex(ValueError, "unapproved"):
            preview.preview(self.catalog, {KEY: "2.0.0"})

    def test_integrity_and_filename(self):
        path = self.add(KEY, VERSION)
        path.write_bytes(path.read_bytes() + b" ")
        with self.assertRaisesRegex(ValueError, "changed package"):
            preview.preview(self.catalog, {KEY: VERSION})
        catalog = preview.document(self.catalog)
        catalog[KEY][VERSION]["file"] = "../outside.json"
        self.catalog.write_text(json.dumps(catalog), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "filename"):
            preview.preview(self.catalog, {KEY: VERSION})

    def test_exclusive_slot(self):
        self.add("wide", VERSION)
        with self.assertRaisesRegex(ValueError, "choose between compact-tracker and wide"):
            preview.preview(self.catalog, {KEY: VERSION, "wide": VERSION})

    def test_read_only_switch_and_stale_preview(self):
        self.add("wide", VERSION)
        self.change("install", HERE / "compact.json")
        before = preview.preview(self.catalog, {KEY: VERSION}, self.db)
        self.change("enable", KEY)
        original = self.db.read_bytes()
        with self.assertRaisesRegex(ValueError, "stale"):
            preview.preview(self.catalog, {KEY: VERSION}, self.db, before["revision"])
        plan = preview.preview(self.catalog, {"wide": VERSION}, self.db)
        self.assertEqual([x["action"] for x in plan["changes"]], ["disable", "install", "enable"])
        self.assertEqual(preview.preview(self.catalog, {KEY: VERSION}, self.db)["changes"], [])
        self.assertEqual(self.db.read_bytes(), original)

    def test_update_and_real_backup_required(self):
        self.change("install", HERE / "compact.json")
        new = self.add(KEY, "2.0.0")
        plan = preview.preview(self.catalog, {KEY: "2.0.0"}, self.db)
        self.assertEqual([x["action"] for x in plan["changes"]], ["update", "enable"])
        self.change("update", new)
        self.assertEqual(preview.preview(self.catalog, {KEY: VERSION}, self.db)["changes"][0]["action"],
                         "rollback")
        self.change("update", self.add(KEY, "3.0.0"))
        with self.assertRaisesRegex(ValueError, "rollback unavailable"):
            preview.preview(self.catalog, {KEY: VERSION}, self.db)

    def test_installed_same_version_different_settings(self):
        self.change("install", HERE / "compact.json")
        self.sample["settings"]["gap"] = 9
        self.add(KEY, VERSION)
        with self.assertRaisesRegex(ValueError, "installed content differs"):
            preview.preview(self.catalog, {KEY: VERSION}, self.db)
