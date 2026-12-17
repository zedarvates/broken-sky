import json
from pathlib import Path
import tempfile
import unittest

from .catalog import WELCOME, alder, audit, export, read_catalog, welcome


class CatalogTests(unittest.TestCase):
    def setUp(self):
        self.source = read_catalog()

    def test_inventory_and_multiple_guard_posts(self):
        report = audit(self.source)
        self.assertEqual(report["placements"], 81)
        self.assertEqual(report["counts"]["npc_spots"], 75)
        self.assertEqual(len(self.source["npc_spots"]["npc_road_warden"]["additional"]), 3)
        self.assertEqual(report["counts"]["quests"], 37)
        self.assertEqual(report["counts"]["items"], 250)

    def test_export_is_new_and_references_resolve(self):
        with tempfile.TemporaryDirectory() as root:
            out = Path(root) / "fixture"
            export(self.source, out)
            with self.assertRaises(FileExistsError):
                export(self.source, out)
            meta = json.loads((out / "broken_sky.json").read_text())
            self.assertEqual(meta["positions"][meta["giver"]], {"x": 0, "z": 0})
            self.assertEqual(meta["positions"][meta["recipient"]], {"x": 152.5, "z": -43.75})
            quest = json.loads((out / f"templates/quests/bs_{WELCOME}.json").read_text(encoding="utf-8"))
            self.assertFalse(quest["is_repeatable"])
            self.assertEqual(quest["objectives"][0]["target_id"], meta["recipient"])
            self.assertEqual(quest["rewards"], {
                "experience": 55, "gold": 5,
                "items": [{"item_id": "bs_it_reeves_badge", "quantity": 1},
                          {"item_id": "bs_it_millwheel_loaf", "quantity": 2}]})
            for item in quest["rewards"]["items"]:
                self.assertTrue((out / "templates/item" / (item["item_id"] + ".json")).is_file())
            for npc in meta["positions"]:
                self.assertTrue((out / "templates/npcs" / (npc + ".json")).is_file())

    def test_unmapped_quest_is_never_silently_flattened(self):
        quest = self.source["quests"][WELCOME]
        quest["steps"].append(quest["steps"][0])
        with self.assertRaises(ValueError):
            welcome(self.source)

    def test_loaf_uses_authored_effect(self):
        food = welcome(self.source)["templates/item/bs_it_millwheel_loaf.json"]
        self.assertEqual(food["broken_sky_food"], dict(duration_ms=10000, combat_ms=6000, max_health_percent=100))
        self.source["items"]["it_millwheel_loaf"]["restores"] = "instant"
        with self.assertRaises(ValueError):
            welcome(self.source)

    def test_vendor_uses_original_stock_and_prices(self):
        docs = {**welcome(self.source), **alder(self.source)}
        stall = docs["broken_sky_shop.json"]
        self.assertAlmostEqual(stall["x"], 164.842)
        self.assertAlmostEqual(stall["z"], -24.883)
        self.assertEqual(docs["templates/npcs/bs_npc_alder.json"]["name"], "Alder Cobb")
        rows = [docs[f"templates/item/{uid}.json"] for uid in stall["offers"]]
        self.assertEqual([x["base_stats"]["value"] for x in rows], [1, 2, 1])
        self.assertEqual([x["name"] for x in rows], ["Millwheel Loaf", "Glade Cider", "Road Biscuit"])
        self.assertTrue(all(x["broken_sky_food"] == rows[0]["broken_sky_food"] for x in rows))

    def test_vendor_rejects_reordered_or_gated_stock(self):
        npc = self.source["npcs"]["npc_alder"]
        npc["sells"].reverse()
        with self.assertRaises(ValueError):
            alder(self.source)
        npc["sells"].reverse()
        npc["sells_after"] = WELCOME
        with self.assertRaises(ValueError):
            alder(self.source)

    def test_vendor_export_requires_combat_and_positive_prices(self):
        with tempfile.TemporaryDirectory() as root:
            out = Path(root) / "fixture"
            with self.assertRaises(ValueError):
                export(self.source, out, shop=True)
            export(self.source, out, shop=True, creatures=True, kits=True)
            self.assertTrue((out / "broken_sky_shop.json").is_file())
        self.source["items"]["it_glade_cider"]["vendor_price_silver"] = 0
        with self.assertRaises(ValueError):
            alder(self.source)

    def test_invalid_or_duplicate_reward_is_refused(self):
        items = self.source["quests"][WELCOME]["rewards"]["items"]
        items.append(items[0])
        with self.assertRaises(ValueError):
            welcome(self.source)
        items.pop()
        for value in (0, -1, 1.1, True, 2**32):
            items[0]["count"] = value
            with self.assertRaises(ValueError):
                welcome(self.source)
