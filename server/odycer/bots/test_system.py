import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

from . import duo, sandbox, unreal, uo


class Flow(unittest.TestCase):
    def test_http_pair(self):
        result = sandbox.run(duo.profile())
        self.assertEqual(result["mode"], "loopback-fixture")
        self.assertEqual(result["reconnected"], ["Aldric", "Lyra"])
        self.assertEqual(result["rewards"], [["55", "5", 1, 2]] * 2)
        self.assertEqual([e["action"] for e in result["events"]], ["accept"]*2 + ["talk"]*2)
        self.assertTrue(all(n > 20 for n in result["inputs"]))
        self.assertNotIn("session", json.dumps(result))

    def test_isolation_and_range(self):
        with sandbox.serve(duo.profile()) as arena:
            client = uo.LocalAccount(arena.port)
            client.session = arena.connect(arena.worlds[0])
            with self.assertRaises(OSError):
                client.call("enter", hero="2")
            client.call("enter", hero="1")
            self.assertEqual(client.call("quest", action="accept", sequence=1)["result"],
                             "out_of_range")
            with self.assertRaises(OSError):
                client.call("quest", action="accept", sequence=1)
            client.call("logout")
            with self.assertRaises(OSError):
                client.call("heroes")

    def test_duplicate_turn_in(self):
        with sandbox.serve(duo.profile()) as arena:
            world = arena.worlds[0]
            world.phase, world.turn_ins = 2, 1
            account = uo.LocalAccount(arena.port)
            account.session = arena.connect(world)
            account.call("enter", hero="1")
            reply = account.call("quest", sequence=1, action="talk")
            self.assertEqual(reply["result"], "wrong_stage")
            self.assertEqual(world.turn_ins, 1)

    def test_corrupt_reconnect(self):
        with sandbox.serve(duo.profile()) as arena:
            def login(index):
                world = arena.worlds[index]
                if world.phase == 2:
                    world.position = (0, 0, 0)
                client = uo.LocalAccount(arena.port)
                client.session = arena.connect(world)
                return client

            with self.assertRaisesRegex(RuntimeError, "Reconnect mismatch"):
                uo.exercise(duo.profile(), login, pause=lambda t: None)
            self.assertFalse(arena.links)

    def test_invalid_grid_before_login(self):
        with tempfile.TemporaryDirectory() as folder, patch("builtins.input") as prompt:
            path = Path(folder) / "wrong.json"
            path.write_bytes(b"{}")
            with self.assertRaisesRegex(ValueError, "Unexpected grid"):
                uo.run(duo.profile(), 7700, path)
            prompt.assert_not_called()

    def test_grid_axis_and_divergence(self):
        account = Mock()
        account.call.side_effect = [
            {"heroes": [{"id": "1", "name": "Lyra"}]},
            {"actor": "1", "zone": uo.GRID, "position": [0, 0, 0]},
            {"result": "ok", "phase": "active", "point": [0, -3]},
            {"actor": "1", "position": [0, 0, -2], "blocked": False}]
        pilot = uo.Pilot(account, "Lyra", [(0, 0), (0, -1)], "active")
        self.assertFalse(pilot.step())
        account.call.assert_called_with("input", sequence=1, dx=0, dz=-1)
        with self.assertRaisesRegex(RuntimeError, "validated grid"):
            pilot.step()

    def test_grid_targets_current_actor(self):
        account = Mock()
        account.call.side_effect = [
            {"heroes": [{"id": "1", "name": "Lyra"}]},
            {"actor": "1", "zone": uo.GRID, "npcs": [
                {"template": "bs_npc_maera", "actor": "54"},
                {"template": "bs_npc_hegga", "actor": "53"}]},
            {"result": "ok", "phase": "offered"},
            {"result": "ok", "phase": "active"}]
        pilot = uo.Pilot(account, "Lyra", [(0, 0)])
        pilot.intent("accept", "active")
        account.call.assert_called_with("quest", action="accept", sequence=2, npc="53")


class Launch(unittest.TestCase):
    def test_flags(self):
        args = unreal.command("engine", 8123, "new.log")
        self.assertIn("-BSAccountsPort=8123", args)
        self.assertIn("-nullrhi", args)
        self.assertIn("-unattended", args)
        self.assertIn("-BSOdycerProbe=1", args)
        self.assertNotIn("SESSION", str(args))

    def test_logs(self):
        log = """SkyClient isolated map=/Engine/Maps/Entry
SkyClient admitted
SkyClient confirmed local and remote movement
SkyClient confirmed welcome reward"""
        unreal.verify(log, 0)
        for text, code in ((log, 1), (log + "SkyClient stopped", 0),
                           (log.replace("reward", ""), 0), (log + ": Error: lost", 0)):
            with self.assertRaises(RuntimeError):
                unreal.verify(text, code)
