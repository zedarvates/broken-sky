import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import Mock, patch

from . import client
from .catalog import export, read_catalog
from .gateway import Link
from .kits import CLASSES, starting_kits
from .world import World


class KitTests(unittest.TestCase):
    def test_default_gear_and_equipment_slots(self):
        source = read_catalog()
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "fixture"
            export(source, path, kits=True)
            kits = json.loads((path / "broken_sky_kits.json").read_text())
            self.assertEqual(set(kits), set(CLASSES))
            self.assertEqual(kits["cl_knight"]["off_hand"], "bs_it_watchmans_shield")
            self.assertEqual(kits["cl_skirmisher"]["main_hand"], "bs_it_needle_daggers")
            ids = set()
            for hero, pieces in kits.items():
                self.assertEqual(len(pieces), 6 if hero == "cl_knight" else 5)
                for slot, uid in pieces.items():
                    self.assertNotIn(uid, ids)
                    ids.add(uid)
                    item = json.loads((path / f"templates/item/{uid}.json").read_text(encoding="utf-8"))
                    self.assertEqual(item["name"], source["items"][uid[3:]]["name"])
                    if slot == "main_hand":
                        self.assertEqual(item["category"], "weapon")
                    else:
                        self.assertEqual(item["armor_properties"]["slot"], slot)
            self.assertEqual(len(ids), 26)

    def test_fail_incomplete_or_wrong_class(self):
        for field, value in (("slot", "feet"), ("start_for", "cl_mage"),
                             ("level", 2), ("for_class", "cl_archer")):
            source = read_catalog()
            source["items"]["it_watchmans_jerkin"][field] = value
            with self.assertRaises(ValueError):
                starting_kits(source)

    def test_only_a_class_intent_reaches_game_server(self):
        world = World(Mock())
        world.send = Mock()
        world.receive = Mock(return_value=struct.pack("!QB", 25, 0))
        link = Link(world)
        for fields in ({"class": "merchant"}, {"class": []}, {"class": None},
                       {"gear": []}, {"silver": 99}, {"class": "cl_knight", "items": []}):
            with self.assertRaises(ValueError):
                link.dispatch("/create", dict(name="Ada", **fields))
        world.send.assert_not_called()
        self.assertEqual(link.dispatch("/create", {"name": "Ada", "class": "cl_mage"}), {"id": "25"})
        world.send.assert_called_once_with(20, b"\x03Ada\x05human\x07cl_mage\0")

    def test_launcher_passes_requested_kit(self):
        with tempfile.TemporaryDirectory() as root:
            exe = Path(root) / "Engine/Binaries/Win64/UnrealEditor.exe"
            exe.parent.mkdir(parents=True)
            exe.touch()
            args = ["client", "--engine", root, "--hero", "Ada", "--create", "--class", "cl_archer"]
            with patch("sys.argv", args), patch("builtins.input", return_value="user"), \
                    patch("getpass.getpass", return_value="test"), patch("subprocess.call", return_value=0), \
                    patch.object(client.LocalAccount, "call") as api:
                api.side_effect = [{"session": "opaque"}, {"heroes": []}, {"id": "25"}, {}]
                self.assertEqual(client.main(), 0)
                self.assertEqual(api.call_args_list[2].kwargs, {"name": "Ada", "class": "cl_archer"})
