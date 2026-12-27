"""Regression checks against the shipped quest, skill and language catalogues."""
import json
from pathlib import Path
import re
import sys
import unittest

GAME = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(GAME / "Tools/Loc"))
import loc

DATA = GAME / "Content/BrokenSky/Data"
ATLAS = (GAME / "Source/BrokenSky/UI/SBSHudAtlas.cpp").read_text(encoding="utf-8")
RECORD = ATLAS.split("void SBSAtlasWindow::PaintAchievements(")[1].split("void SBSAtlasWindow::OnFocusLost")[0]


def thresholds(name):
    values = RECORD.split(f" {name}[] = {{")[1].split("}")[0]
    return [int(value) for value in values.split(",")]


class AchievementChecks(unittest.TestCase):
    def test_reachable(self):
        classes = json.loads((DATA / "classes.json").read_text(encoding="utf-8"))
        quests = json.loads((DATA / "quests.json").read_text(encoding="utf-8"))["quests"]
        for key, cap in [("Levels", classes["levels"]["max_level"]), ("Missions", len(quests))]:
            goals = thresholds(key)
            self.assertEqual(len(goals), 4)
            self.assertEqual(goals, sorted(set(goals)))
            self.assertTrue(0 < goals[0] <= goals[-1] <= cap)
        for hero in classes["classes"]:
            self.assertGreaterEqual(len(hero["skills"]), 4)
        regions = re.findall(r'TEXT\("(\w+)"\)', RECORD.split(" Regions[] = {")[1].split("}")[0])
        self.assertEqual(len(set(regions)), 4)
        self.assertTrue(set(regions) <= {q["region"] for q in quests})

    def test_points(self):
        values = thresholds("Values")
        self.assertEqual(len(values), 6)
        self.assertEqual(values, sorted(set(values)))
        self.assertEqual(values[0], 0)
        self.assertEqual(4 * sum(values[1:5]) + values[5], 380)

    def test_french(self):
        translations = loc.translations("fr")
        for text in re.findall(r'BS(?:LOC|FMT)\("([^"]+)"', RECORD):
            with self.subTest(text=text):
                self.assertIn(text, translations)
                self.assertFalse(loc.problems(text, translations[text], "fr"))


if __name__ == "__main__":
    unittest.main()
