import hashlib
from pathlib import Path
import struct
import tempfile
import unittest

from stage import read, stage, write


class WestFieldStageTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.source = Path(tmp.name) / "fixture"
        self.runtime = Path(tmp.name) / "runtime"
        self.zone = self.source / "broken_sky_zone.json"
        templates = self.source / "templates"
        for name in ("game_addons", "planets", "item", "item_catalogs", "quests"):
            (templates / name).mkdir(parents=True)
        write(self.source / "asset_registry.json", dict(version=1, assets={"Assets/a": "a" * 64,
                                                                        "templates/stale.json": "b" * 64}))
        write(self.zone, dict(map="/Game/BrokenSky/Maps/L_Zone", low=[-1, 0],
                              width=2, height=2, step=50, floors=[100, 200, None, 400]))
        write(templates / "game_addons/sky_west.json",
              dict(game="broken_sky", terrain_sha256=hashlib.sha256(self.zone.read_bytes()).hexdigest()))
        write(templates / "planets/sosaria.json", dict(primary=True, weather_profile="temperate_terrestrial"))
        write(self.source / "broken_sky.json", dict(quest="bs_q_the_reeves_welcome"))
        write(templates / "quests/bs_q_the_reeves_welcome.json", dict(id=710001))
        write(templates / "quests/marais.json", dict(id="shared_bootstrap"))
        for quest in ("temporal_paradox_investigation", "temporal_mysteries_awakening", "summoner_training_quest"):
            write(templates / "quests" / (quest + ".json"), dict(id="unsupported"))
        write(templates / "item/bs_loaf.json", dict(id="bs_loaf"))
        for folder in ("item", "item_catalogs"):
            for name in ("wings", "sets"):
                write(templates / folder / (name + ".json"), [dict(id=name)])

    def test_scoped_profile(self):
        factions = self.source / "factions.json"
        write(factions, [dict(id="dawnglade_settlers")])
        result = stage(self.source, self.runtime, factions)
        self.assertEqual(read(self.runtime / "templates/guilds/broken_sky_factions.json"), read(factions))
        self.assertEqual(result["redis_host"], "")
        self.assertEqual(result["chat_host"], "")
        self.assertEqual(result["chunks"], 2)
        registry = read(self.runtime / "asset_registry.json")
        self.assertEqual(registry["manifest_hash"], result["manifest"])
        self.assertNotIn("templates/stale.json", registry["assets"])
        self.assertEqual(registry["assets"]["Assets/a"], "a" * 64)
        self.assertIn("templates/item_catalogs/sets.json", registry["assets"])
        templates = self.runtime / "templates"
        self.assertEqual(read(templates / "planets/sosaria.json"), dict(primary=True, weather_profile="clear"))
        self.assertEqual(read(self.source / "templates/planets/sosaria.json")["weather_profile"], "temperate_terrestrial")
        self.assertEqual(read(self.runtime / "config/databases.json"), {"clusters": {}})
        self.assertEqual({p.stem for p in (templates / "quests").iterdir()},
                         {"bs_q_the_reeves_welcome", "marais"})
        self.assertEqual([p.stem for p in (templates / "item").iterdir()], ["bs_loaf"])
        for name in ("sets", "wings"):
            self.assertEqual(read(templates / "item_catalogs" / (name + ".json")), [dict(id=name)])
        self.assertEqual(self.zone.read_bytes(), (self.runtime / self.zone.name).read_bytes())
        tiles = Path(result["tiles"])
        rows = list(struct.iter_unpack("<iifffB", (tiles / "world_data.bin").read_bytes()))
        self.assertEqual(rows, [(-1, 0, -1., 0., 0., 0), (0, 0, 0., 0., 0., 0)])
        for file in ("spawns.bin", "resources.bin"):
            self.assertEqual((tiles / file).read_bytes(), bytes(4))

    def test_conflicting_catalog_rejected(self):
        write(self.source / "templates/item/sets.json", [dict(id="another")])
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            stage(self.source, self.runtime)

    def test_wrong_terrain_rejected(self):
        self.zone.write_bytes(b"{}")
        with self.assertRaisesRegex(ValueError, "digest"):
            stage(self.source, self.runtime)

    def test_no_overwrite(self):
        self.runtime.mkdir()
        with self.assertRaises(FileExistsError):
            stage(self.source, self.runtime)
        with self.assertRaises(ValueError):
            stage(self.source, self.source / "out")


if __name__ == "__main__":
    unittest.main()
