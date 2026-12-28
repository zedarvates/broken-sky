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
        for job in ("mining", "smithing", "herbalism", "alchemy",
                    "woodcutting", "carpentry", "fishing", "cooking"):
            key = "profession-" + job
            row = index[key]["1.0.0"]
            source = (HERE / row["file"]).read_text()
            self.assertEqual(hashlib.sha256(source.encode()).hexdigest(), row["sha256"])
            package = manage.parse_package(source)
            self.assertEqual((package["slot"], package["id"]), (key, key))
            spec = slots.get_slot(key)
            self.assertEqual(spec["env_var"], "BS_" + job.upper())
            self.assertEqual(spec["format_env"](package["settings"]), "1:1:1")
            self.assertEqual(spec["format_env"](dict(first_recipe=4, show_stock=0)), "1:4:0")
            with self.assertRaises(ValueError):
                spec["validate"](dict(first_recipe=1, show_stock=2))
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

    def test_practice_progression(self):
        data = json.loads((HERE.parents[1] / "game/Content/BrokenSky/Data/professions_practice.json")
                          .read_text(encoding="utf8"))
        self.assertEqual(data["names"], ["Bûcheronnage", "Menuiserie", "Pêche", "Cuisine"])
        self.assertEqual(len(data["tools"]), 4)
        self.assertEqual(len(data["recipes"]), 16)
        self.assertEqual(len(set(data["items"])), 16)
        self.assertEqual(data["items"][6], "Canne en frêne")
        self.assertEqual(data["items"][13:], ["Perche pochée", "Soupe de truite", "Marmite des cimes"])
        # Successful actions separated by cooldowns. No lucky yields, trade or starter stock.
        for start in (0, 8):
            stock = [0] * 16
            rank = [1] * 4
            made = set()
            for step in (0, 1, 0, 2, 0, 3, 2, 4, 5, 4, 6, 4, 7):
                product = start + step
                recipe = data["recipes"][product]
                self.assertEqual(bool(recipe["needs"]), step >= 4)
                self.assertLessEqual(recipe["rank"], rank[product // 4])
                self.assertTrue(1 <= recipe["delay"] <= 60)
                self.assertTrue(0 < recipe["amount"] <= 99)
                self.assertEqual(len(dict(recipe["needs"])), len(recipe["needs"]))
                for item, amount in recipe["needs"]:
                    self.assertTrue(start <= item < product)
                    self.assertTrue(0 < amount <= stock[item])
                    stock[item] -= amount
                stock[product] += recipe["amount"]
                rank[product // 4] += 1
                made.add(product)
            self.assertEqual(made, set(range(start, start + 8)))

    def test_local_indices_are_never_wire_recipes(self):
        for recipe in range(16, 32):
            for phase in ({}, {"phase": "start"}, {"phase": "finish"}, {"phase": "cancel"}):
                with self.assertRaises(ValueError):
                    professions.workshop(self, self.intent | {"recipe": recipe} | phase, "west", OSError)
        self.assertIsNone(self.sent)
        professions.workshop(self, self.intent | {"recipe": 255}, "west", OSError)
        self.assertEqual(self.sent[9], 255)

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

    def test_second_book_wire_and_meals(self):
        calls = []
        def page(code):
            calls.append(self.sent[9])
            second = 64 <= calls[-1] <= 114 or calls[-1] == 254
            data = [129, 130, 3, 4] + [4]*16 if second else [2]*4 + [3]*16
            return self.sent + bytes([0, 0, 0, 0, 4] + data)
        self.receive = page
        for recipe, phase, raw in [(16,"start",80), (27,"finish",75), (24,"cancel",104),
                                    (20,None,68), (29,"eat",112), (31,"eat",114), (255,None,255), (4,None,4)]:
            args = dict(edition=2, recipe=recipe)
            if phase:
                args["phase"] = phase
            reply = professions.workshop(self, self.intent | args, "west", OSError)
            self.assertEqual(calls[-2:], [raw, 255 if 16 <= recipe < 32 else 254])
            self.assertEqual(reply["rank"], [2]*4 + [1,2,3,4])
            self.assertEqual(reply["stock"], [3]*16 + [4]*16)
            self.assertEqual(reply["charges"], 3)
        for args in (dict(recipe=28, phase="eat"), dict(recipe=31, phase="start"), dict(recipe=24),
                     dict(recipe=64), dict(recipe=31, charges=3), dict(edition=True)):
            with self.assertRaises(ValueError):
                professions.workshop(self, self.intent | {"edition": 2} | args, "west", OSError)

    def test_mixed_revisions_fail_without_replay(self):
        calls = []
        def page(code):
            calls.append(self.sent[9])
            return self.sent + bytes([0,0,0,0,len(calls)] + [1]*4 + [0]*16)
        self.receive = page
        with self.assertRaises(OSError):
            professions.workshop(self, self.intent | dict(edition=2, recipe=20), "west", OSError)
        self.assertEqual(calls, [68,255])

    def test_bad_reply(self):
        self.receive = lambda _: bytes(39)
        with self.assertRaises(OSError):
            professions.workshop(self, self.intent, "west", OSError)


if __name__ == "__main__":
    unittest.main()
