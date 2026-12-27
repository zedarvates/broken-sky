import hashlib
import json
from pathlib import Path
import sys
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import manage
import professions
import slots


class WorkshopTests(unittest.TestCase):
    def test_packages(self):
        index = json.loads((HERE / "catalog.json").read_text())
        for job in ("mining", "smithing", "herbalism", "alchemy"):
            key = "profession-" + job
            row = index[key]["1.0.0"]
            source = (HERE / row["file"]).read_text()
            self.assertEqual(hashlib.sha256(source.encode()).hexdigest(), row["sha256"])
            package = manage.parse_package(source)
            self.assertEqual((package["slot"], package["id"]), (key, key))
            spec = slots.get_slot(key)
            self.assertEqual(spec["format_env"](package["settings"]), "1:1:1")
            with self.assertRaises(ValueError):
                spec["validate"](dict(first_recipe=5, show_stock=1))

    def test_book(self):
        data = json.loads((HERE.parents[1] / "game/Content/BrokenSky/Data/professions.json").read_text(encoding="utf8"))
        self.assertEqual(len(data["recipes"]), 16)
        self.assertEqual(len(set(data["items"])), 16)
        for i, recipe in enumerate(data["recipes"]):
            self.assertEqual(bool(recipe["needs"]), bool(i//4 % 2))
            if i%4 == 0:
                self.assertEqual(recipe["rank"], 1)
            for item, amount in recipe["needs"]:
                self.assertTrue(i//8*8 <= item < i and 0 < amount <= 99)

    def setUp(self):
        self.runtime, self.nonce, self.zone = 9, 18, "west"
        self.intent = dict(sequence=1, recipe=4, revision=3)
        self.sent = None

    def send(self, code, payload):
        self.assertEqual(code, 50)
        self.sent = payload

    def receive(self, code):
        self.assertEqual(code, 51)
        return self.sent + bytes([0,0,0,0,4]+[2]*4+[3]*16)

    def test_codec(self):
        reply = professions.workshop(self, self.intent, "west", OSError)
        self.assertEqual(self.sent.hex(), "e600000012000000010400000003")
        self.assertEqual(reply, dict(sequence=1, result="ok", revision=4, rank=[2]*4, stock=[3]*16))

    def test_reject_injection(self):
        for bad in (dict(recipe=True), dict(recipe=16), dict(stock=[]), dict(character=1), dict(revision=-1)):
            with self.assertRaises(ValueError):
                professions.workshop(self, self.intent | bad, "west", OSError)
        self.assertIsNone(self.sent)

    def test_harvest_phases(self):
        for recipe in (0, 3, 8, 11):
            for phase, offset in (("start", 16), ("finish", 0), ("cancel", 32)):
                professions.workshop(self, self.intent | dict(recipe=recipe, phase=phase), "west", OSError)
                self.assertEqual(self.sent[9], recipe + offset)
        for args in (dict(recipe=0), dict(recipe=0, phase="instant"), dict(recipe=4, phase="start"),
                     dict(recipe=8, phase="start", roll=0), dict(recipe=8, phase="start", duration=0)):
            with self.assertRaises(ValueError):
                professions.workshop(self, self.intent | args, "west", OSError)

    def test_harvest_results(self):
        for code, label in enumerate(("started", "busy", "early", "cancelled", "interrupted", "failed", "extra"), 10):
            self.receive = lambda _: self.sent + bytes([code,0,0,0,4]+[2]*4+[3]*16)
            reply = professions.workshop(self, self.intent | dict(recipe=0, phase="finish"), "west", OSError)
            self.assertEqual(reply["result"], label)

    def test_bad_reply(self):
        self.receive = lambda _: bytes(39)
        with self.assertRaises(OSError):
            professions.workshop(self, self.intent, "west", OSError)


if __name__ == "__main__":
    unittest.main()
