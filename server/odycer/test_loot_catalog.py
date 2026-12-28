import json
from pathlib import Path
import tempfile
import unittest

from .catalog import check_loot, export, read_catalog


class LootCatalogTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name) / "runtime"
        self.catalog = read_catalog()
        export(self.catalog, self.root, creatures=True)
        self.items = self.root / "templates/item"
        self.core = self.items / "bs_it_driftstone_core.json"
        self.pebble = self.items / "bs_it_drift_pebble.json"

    def test_partial_runtime_restores_both_drops(self):
        expected = [file.read_bytes() for file in (self.core, self.pebble)]
        self.core.unlink()
        self.pebble.unlink()
        with self.assertRaisesRegex(ValueError, "Missing loot templates"):
            check_loot(self.root, self.catalog)
        check_loot(self.root, self.catalog, install_missing=True)
        self.assertEqual(expected, [file.read_bytes() for file in (self.core, self.pebble)])
        self.assertEqual(len(check_loot(self.root, self.catalog)), 2)

    def test_conflict_prevents_partial_repair(self):
        self.core.unlink()
        self.pebble.write_text("{}", encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            check_loot(self.root, self.catalog, install_missing=True)
        self.assertFalse(self.core.exists())
        self.assertEqual(self.pebble.read_text(), "{}")

    def test_unknown_drop_is_rejected(self):
        path = self.root / "templates/monsters/bs_cr_driftstone.json"
        doc = json.loads(path.read_text(encoding="utf8"))
        doc["loot_table"]["common_drops"][0]["item"] = "other"
        path.write_text(json.dumps(doc), encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Unexpected monster"):
            check_loot(self.root, self.catalog, install_missing=True)
