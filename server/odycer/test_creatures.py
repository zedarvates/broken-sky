import json
from pathlib import Path
import tempfile
import unittest

from .catalog import export, read_catalog
from .creatures import monster_templates, parse_respawn_override_env


class CreatureTests(unittest.TestCase):
    def test_pursuit_uses_template_speeds(self):
        source = read_catalog()
        row = source["creatures"]["cr_driftstone"]
        for pace in (450, 320):
            row["speeds"]["run_cm_s"] = pace
            doc = monster_templates(source)["templates/monsters/bs_cr_driftstone.json"]["broken_sky"]
            self.assertEqual(doc["speeds"], dict(walk_cm_s=250, run_cm_s=pace))
            self.assertEqual((doc["leash_cm"], doc["stand_percent"], doc["return_heal_percent_s"]),
                             (3000, 80, 50))

    def test_pursuit_rejects_bad_motion_settings(self):
        for key, value in (("run_cm_s", 501), ("run_cm_s", 249), ("walk_cm_s", True),
                           ("walk_cm_s", 0), ("run_cm_s", 300.5)):
            source = read_catalog()
            source["creatures"]["cr_driftstone"]["speeds"][key] = value
            with self.assertRaises(ValueError):
                monster_templates(source)
        for limit in (799, 6401):
            source = read_catalog()
            source["creatures"]["cr_driftstone"]["leash_cm"] = limit
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_driftstone_respawn_timer(self):
        source = read_catalog()
        row = source["creatures"]["cr_driftstone"]
        self.assertEqual(row["respawn_s"], 45)
        for seconds in (45, 70):
            row["respawn_s"] = seconds
            doc = monster_templates(source)["templates/monsters/bs_cr_driftstone.json"]
            self.assertEqual(doc["broken_sky"]["respawn_s"], seconds)
        for seconds in (False, 0, -1, 0.1, 2**32):
            row["respawn_s"] = seconds
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_native_driftstone_loot(self):
        docs = monster_templates(read_catalog())
        table = docs["templates/monsters/bs_cr_driftstone.json"]["loot_table"]
        self.assertIs(table["category_fallback"], False)
        self.assertEqual(table["currency"], {"enabled": False, "chance": 0})
        self.assertEqual(table["common_drops"], [
            dict(item="bs_it_driftstone_core", chance=.35, min_quantity=1, max_quantity=1),
            dict(item="bs_it_drift_pebble", chance=.05, min_quantity=1, max_quantity=1)])
        pebble = docs["templates/item/bs_it_drift_pebble.json"]
        self.assertEqual(pebble["broken_sky"]["slot"], "trinket")
        self.assertEqual(pebble["requirements"], {"level": 2})
        self.assertEqual(docs["templates/item/bs_it_driftstone_core.json"]["base_stats"], {"value": 4})

    def test_no_silent_drop_conversion(self):
        for extra in (dict(quest=next(iter(read_catalog()["quests"]))),
                      dict(item="silver"), dict(count=2), dict(item="it_drift_pebble")):
            source = read_catalog()
            source["creatures"]["cr_driftstone"]["drops"][0].update(extra)
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_round_trip(self):
        source = read_catalog()
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "fixture"
            export(source, path, creatures=True, kits=True)
            index = json.loads((path / "broken_sky_creatures.json").read_text())
            self.assertEqual(index["ids"], sorted("bs_"+key for key in source["creatures"]))
            self.assertEqual(len(index["ids"]), 24)
            camps = population = 0
            for uid in index["ids"]:
                row = source["creatures"][uid[3:]]
                doc = json.loads((path / "templates/monsters" / (uid+".json")).read_text("utf8"))
                self.assertEqual(doc["id"], uid)
                self.assertEqual(doc["base_stats"]["health"], row["health"])
                data = doc["broken_sky"]
                for key in ("xp", "attack", "drops", "behaviour", "respawn_s"):
                    self.assertEqual(data[key], row.get(key))
                for camp, spawn in zip(data["camps"], row["spawns"], strict=True):
                    self.assertEqual(camp["level"], spawn.get("level", row["level"]))
                    self.assertEqual(camp["count"], spawn["count"])
                    self.assertEqual(camp["radius"]*100, spawn["radius_cm"])
                    self.assertEqual([camp["x"]*100-153125, camp["z"]*100+56750], spawn["cm"])
                    camps += 1
                    population += camp["count"]
            self.assertEqual((camps, population), (40, 118))

    def test_no_implicit_export(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "fixture"
            export(read_catalog(), path)
            self.assertFalse((path / "templates/monsters").exists())
            self.assertFalse((path / "broken_sky_creatures.json").exists())

    def test_invalid_profiles(self):
        for field, value in [("health", True), ("behaviour", "unknown"), ("attack", None),
                             ("xp", -1), ("level", 65536), ("id", "../wolf")]:
            source = read_catalog()
            source["creatures"]["cr_grey_wolf"][field] = value
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_invalid_camps_attacks_and_drops(self):
        for group, field, value in [
                ("spawns", "cm", [0, float("nan")]), ("spawns", "count", 0),
                ("spawns", "radius_cm", -1), ("spawns", "level", False),
                ("attack", "damage", [9, 7]), ("attack", "interval_s", 0),
                ("drops", "chance", 2), ("drops", "item", "missing"),
                ("drops", "count", [3, 1]), ("drops", "quest", "missing")]:
            source = read_catalog()
            data = source["creatures"]["cr_grey_wolf"][group]
            (data if group == "attack" else data[0])[field] = value
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_addon_respawn_override_preserves_authored_catalog_and_rewards(self):
        self.assertEqual(parse_respawn_override_env(""), {})
        parsed = parse_respawn_override_env("1:cr_driftstone:60")
        self.assertEqual(parsed, {"cr_driftstone": 60})
        for bad in ("2:cr_driftstone:60", "1:cr_driftstone:4", "1:cr_driftstone:3601", "1:bad:60", "1:cr_driftstone:abc"):
            with self.assertRaises(ValueError):
                parse_respawn_override_env(bad)

        source = read_catalog()
        baseline_doc = monster_templates(source)["templates/monsters/bs_cr_driftstone.json"]
        overridden_doc = monster_templates(source, respawn_overrides=parsed)["templates/monsters/bs_cr_driftstone.json"]
        self.assertEqual(source["creatures"]["cr_driftstone"]["respawn_s"], 45)
        self.assertEqual(baseline_doc["broken_sky"]["respawn_s"], 45)
        self.assertEqual(overridden_doc["broken_sky"]["respawn_s"], 60)
        self.assertEqual(overridden_doc["loot_table"], baseline_doc["loot_table"])

        with self.assertRaises(ValueError):
            monster_templates(source, respawn_overrides={"cr_unknown": 60})

        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "export"
            export(source, path, creatures=True, respawn_overrides=parsed)
            written = json.loads((path / "templates/monsters/bs_cr_driftstone.json").read_text(encoding="utf-8"))
            self.assertEqual(written["broken_sky"]["respawn_s"], 60)
