"""Check the staged Broken Sky catalog, wire budgets and scenario. No game launch."""
import json
import os
import re
from pathlib import Path
import unittest

GAME = Path(__file__).resolve().parents[1]
DATA = GAME / "Content/BrokenSky/Data"
RULES = DATA / "realm_rules.json"
DOC = json.loads(RULES.read_text(encoding="utf-8"))
SPECS = [r for g in DOC["groups"] for r in g["rules"]]
VALUES = DOC["values"]


class Rules(unittest.TestCase):
    def test_schema(self):
        self.assertEqual(DOC["version"], 1)
        self.assertEqual(len(DOC["groups"]), 13)
        self.assertLessEqual(len(SPECS), 240)
        self.assertCountEqual([s["id"] for s in SPECS], list(VALUES))
        for s in SPECS:
            self.assertIs(type(VALUES[s["id"]]), int)
            self.assertTrue(0 <= s["min"] <= VALUES[s["id"]] <= s["max"] <= 1000000)
            self.assertTrue(0 < s["step"] <= 1000)
            self.assertIs(type(s["active"]), bool)
            self.assertIs(type(s["uo_active"]), bool)
        for profile in DOC["profiles"]:
            for key, value in profile["values"].items():
                s = next(s for s in SPECS if s["id"] == key)
                self.assertTrue(s["active"] and s["min"] <= value <= s["max"])

    def test_capabilities(self):
        ue = {r["id"] for r in SPECS if r["active"]}
        zig = {r["id"] for r in SPECS if r["uo_active"]}
        self.assertEqual(len(SPECS), 203)
        self.assertEqual(ue | zig, set(VALUES))
        self.assertEqual((len(ue), len(zig), len(ue & zig)), (189, 74, 60))
        self.assertTrue({"rest_enabled", "rest_offline", "rest_cap", "rest_quest",
                         "rest_combat", "wb_enabled", "wb_respawn", "wb_players",
                         "world_boss_xp", "world_boss_damage", "world_boss_hp"} <= ue & zig)
        self.assertTrue({"wb_lock", "wb_ranking", "trade_tax", "party", "guild_size"} <= ue)
        self.assertTrue({"harvest", "nodes", "yield", "craft_xp", "craft_level"} <= zig)
        legacy = {s["id"]: s["legacy_default"] for s in SPECS if "legacy_default" in s}
        self.assertEqual(legacy["craft_level"], 100)
        self.assertEqual(legacy["wb_lock"], 24)
        self.assertEqual(VALUES["wb_lock"], 0)
        self.assertEqual(VALUES["party"], 6)
        for key in legacy:
            self.assertNotEqual(legacy[key], VALUES[key])
        self.assertLess(len(RULES.read_bytes()), 256 * 1024)

    def test_schedule(self):
        params = DOC["modifiers"]
        self.assertIn(params["utc_start"], range(24))
        self.assertIn(params["utc_end"], range(25))
        self.assertNotEqual(params["utc_start"], params["utc_end"])
        self.assertIn(params["radius_m"], range(1, 10001))
        for key in ("zone_cap", "scheduled_cap"):
            self.assertIn(params[key], range(1, 26))
        for key in ("event_xp_percent", "event_loot_percent", "zone_xp_percent"):
            self.assertIn(params[key], range(1001))
        for key in ("event_bonus", "event_expiry", "zone_override", "zone_cap", "scheduled_cap"):
            self.assertEqual(VALUES[key], 0)
            spec = next(s for s in SPECS if s["id"] == key)
            self.assertTrue(spec["active"] and not spec["uo_active"])

    def test_curve(self):
        levels = json.loads((DATA / "classes.json").read_text(encoding="utf-8"))["levels"]
        self.assertEqual(VALUES["level_cap"], levels["max_level"])
        self.assertEqual([VALUES[f"xp_{n}"] for n in range(1, 25)], levels["xp_to_next"])

    def test_payloads(self):
        upper = {s["id"]: s["max"] for s in SPECS}
        self.assertLessEqual(len(("2147483647," + ",".join(map(str,upper.values()))).encode()), 2048)
        body = json.dumps(dict(version=1, values=upper, base_values=upper), separators=(",",":"))
        self.assertLessEqual(len(body.encode()), 32768)

    def test_consumers(self):
        root = GAME / "Source/BrokenSky"
        code = "\n".join(p.read_text(encoding="utf-8") for d in
                         ["Net","Combat","Creatures","Items","Mounts","Player","Quests","Party","Core","Travel","UI","Movement"]
                         for p in (root / d).glob("*") if p.suffix in (".h", ".cpp") if p.name != "BSOdycerRules.cpp")
        for s in SPECS:
            if s["active"] and not s["id"][3:].isdigit():
                self.assertTrue('TEXT("' + s["id"] + '")' in code, s["id"])
        scenario = (GAME / "Tools/Tests/admin_rules.txt").read_text(encoding="utf-8")
        self.assertEqual(scenario.count("BSDevExpect ")-1, int(scenario.split("BSDevExpect total ")[1].split()[0]))

    @unittest.skipUnless(os.environ.get("BS_UO_ROOT"), "Set BS_UO_ROOT for server comparison")
    def test_server(self):
        server = Path(os.environ["BS_UO_ROOT"]) / "templates/broken_sky/rules.json"
        self.assertEqual(RULES.read_bytes(), server.read_bytes())
        handlers = server.parents[2] / "src/networking/handlers"
        rules = (handlers / "broken_sky_rules.zig").read_text(encoding="utf-8")
        allow = rules.split("fn supported(", 1)[1].split("if (!std.mem.startsWith", 1)[0]
        names = set(re.findall(r'"([a-z_]+)"', allow)) | {f"xp_{n}" for n in range(1, 25)}
        for part in ("rest", "realms", "services"):
            code = (handlers / f"broken_sky_{part}.zig").read_text(encoding="utf-8")
            settings = code.split("pub const Settings = struct {", 1)[1].split("};", 1)[0]
            names.update(re.findall(r"^    ([a-z_]+): (?:bool|u32) =", settings, re.M))
        self.assertEqual({s["id"] for s in SPECS if s["uo_active"]}, names.intersection(VALUES))


if __name__ == "__main__":
    unittest.main()
