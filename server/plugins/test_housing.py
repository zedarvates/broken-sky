"""H01. Offline catalog, registry and UO handoff. No realm or game save."""
import json
from pathlib import Path
import sqlite3
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import manage
import preview
import uo_adapter


class HousingContract(unittest.TestCase):
    def setUp(self):
        self.package = manage.read_package(HERE / "housing.json")
        self.schema = preview.document(HERE / "housing.schema.json")
        self.adapter = uo_adapter.UOAdapter()

    def test_isolated_profile_and_digest(self):
        pins = preview.document(HERE / "profile_housing.json")
        self.assertEqual(pins, {"housing": "1.0.0"})
        catalog = HERE / "catalog.json"
        entry = preview.document(catalog)["housing"]["1.0.0"]
        self.assertEqual((entry["requires"], entry["optional"]), ({}, {}))
        self.assertEqual(entry["file"], "housing.json")
        result = preview.preview(catalog, pins, authority="uo", adapter=self.adapter)
        self.assertEqual(result["order"], ["housing"])
        self.assertEqual(result["warnings"], [])
        self.assertEqual(result["effect"], "next host start")
        self.assertEqual(result["impact"]["housing"]["capability"], "housing.v1")
        with self.assertRaisesRegex(ValueError, "authority unreal"):
            preview.preview(catalog, pins)
        exported = self.adapter.export_overrides([self.package])
        self.assertEqual(exported["features"], {"player-housing": {
            "plugin_id": "housing", "version": "1.0.0", "settings": self.package["settings"]}})

    def test_registry_opt_in_and_clear(self):
        db = sqlite3.connect(":memory:")
        self.addCleanup(db.close)

        def run(action, package=None):
            with db:
                return manage.apply(db, action, package, "housing")

        run("install", self.package)
        self.assertEqual(run("environment")["BS_HOUSING_ADDON"], "")
        run("enable")
        self.assertEqual(list(run("config")["active"]), ["player-housing"])
        self.assertEqual(json.loads(run("environment")["BS_HOUSING_ADDON"]), self.package["settings"])
        run("disable")
        self.assertEqual(run("config")["active"], {})
        self.assertEqual(run("environment")["BS_HOUSING_ADDON"], "")

    def test_isolated_realm_export(self):
        self.addCleanup(setattr, sys, "path", sys.path.copy())
        sys.path.insert(0, str(HERE.parents[1] / "game/Tools"))
        from export_realm import export_realm
        with tempfile.TemporaryDirectory() as temp:
            rules = export_realm(Path(temp) / "realm")
            self.assertTrue(rules.is_file())
            self.assertEqual(rules.with_name("housing.json").read_bytes(),
                             (HERE / "housing.json").read_bytes())

    def test_exact_identity(self):
        self.assertEqual(set(self.schema["required"]), set(self.package))
        for key, spec in self.schema["properties"].items():
            if key == "settings":
                continue
            self.assertEqual(self.package[key], spec["const"])
            missing = self.package.copy()
            del missing[key]
            with self.subTest(key=key), self.assertRaises(ValueError):
                manage.parse_package(json.dumps(missing))
        for key, value in (("capabilities", []), ("authority", "any"), ("target", "server"),
                           ("apply_mode", "hot-apply"), ("id", "other"), ("api", ">=0.1.0 <2.0.0"),
                           ("version", "2.0.0"), ("author", "unknown")):
            with self.subTest(key=key), self.assertRaises(ValueError):
                manage.parse_package(json.dumps({**self.package, key: value}))

    def test_schema_defaults_and_boundaries(self):
        schema = self.schema["properties"]["settings"]
        settings = self.package["settings"]
        self.assertEqual(set(schema["required"]), set(settings))
        self.assertFalse(schema["additionalProperties"])
        self.assertEqual(settings, {k: v["default"] for k, v in schema["properties"].items()})

        def parse(values):
            return manage.parse_package(json.dumps(dict(self.package, settings=values)))

        with self.assertRaises(ValueError):
            parse(dict(settings, co_owner=True))
        for key, spec in schema["properties"].items():
            with self.subTest(key=key):
                with self.assertRaises(ValueError):
                    parse({k: v for k, v in settings.items() if k != key})
                if spec["type"] == "boolean":
                    valid, invalid = [True, False], [0, 1, "true", None]
                else:
                    lo, hi = spec["minimum"], spec["maximum"]
                    valid, invalid = [lo, hi], [lo - 1, hi + 1, True, 1.5, "1"]
                for value in valid:
                    parse({**settings, key: value})
                for value in invalid:
                    with self.assertRaises(ValueError):
                        parse({**settings, key: value})


if __name__ == "__main__":
    unittest.main()
