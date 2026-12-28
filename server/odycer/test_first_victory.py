"""Odycer-only follow-up: the client never posts progress, identity or a reward."""
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import Mock

from .catalog import FIRST_VICTORY, export, read_catalog
from .gateway import Link
from .quest import REPLY
from .world import ProtocolError


class FirstVictoryTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=30, nonce=9, zone="a" * 64)
        self.link = Link(self.world)

    def packet(self, phase, seq=1, status=0, nonce=9, height=7.0):
        self.world.receive.return_value = REPLY.pack(
            2, status, phase, nonce, seq, 25.5, -4.0, 1, 55, 10 if phase == 5 else 5, 1, 2
        ) + struct.pack("!f", height)

    def test_authored_west_only_single_kill_and_single_reward(self):
        with tempfile.TemporaryDirectory() as root:
            west, legacy = Path(root) / "west", Path(root) / "legacy"
            source = read_catalog()
            export(source, west, creatures=True)
            export(source, legacy)
            path = Path("templates/quests") / (FIRST_VICTORY + ".json")
            self.assertFalse((legacy / path).exists())
            row = json.loads((west / path).read_text(encoding="utf-8"))
            self.assertEqual((FIRST_VICTORY, row["id"]), ("bs_q_first_driftstone", 710002))
            self.assertEqual(row["prerequisite_quest_id"], "bs_q_the_reeves_welcome")
            self.assertTrue((west / "templates/quests/bs_q_the_reeves_welcome.json").exists())
            self.assertIs(row["is_repeatable"], False)
            objective, = row["objectives"]
            self.assertEqual((objective["objective_type"], objective["target_id"], objective["quantity_required"]),
                             ("kill_monster", "bs_cr_driftstone", 1))
            self.assertTrue((west / "templates/monsters/bs_cr_driftstone.json").exists())
            self.assertEqual(row["rewards"], {"experience": 0, "gold": 5, "items": []})

    def test_route_and_resume_keep_welcome_complete(self):
        for seq, action, phase, name in [(1, "journal", 0, "Hegga"), (2, "accept", 1, "Maera"),
                                        (3, "talk", 4, "Driftstone")]:
            self.packet(phase, seq)
            args = {} if seq == 1 else {"npc": str(300 + seq)}
            reply = self.link.dispatch("/quest", dict(sequence=seq, action=action, **args))
            self.assertEqual(reply["target"], name)
            if seq < 3:
                self.assertNotIn("first_victory", reply)
        self.assertEqual((reply["phase"], reply["first_victory"]), ("completed", "active"))
        self.assertEqual((reply["point"], reply["height"]), ([25.5, -4], 7))
        self.assertEqual(self.world.send.call_args.args, (70, struct.pack("!BIIBQ", 2, 9, 3, 2, 303)))
        self.packet(5, 4)
        won = self.link.dispatch("/quest", dict(sequence=4, action="journal"))
        self.assertEqual((won["phase"], won["first_victory"], won["silver"]), ("completed", "completed", "10"))
        self.assertNotIn("point", won)
        self.assertNotIn("target", won)
        self.world.nonce = 21
        self.packet(5, nonce=21)
        resumed = Link(self.world).dispatch("/quest", dict(sequence=1, action="journal"))
        self.assertEqual(resumed, {**won, "sequence": 1})

    def test_replay_and_client_credit_are_rejected(self):
        request = dict(sequence=1, action="journal")
        for extra in (dict(first_victory="completed"), dict(participant="1"), dict(silver=5),
                      dict(action="win"), dict(damage=42), dict(npc="10"), dict(phase=5)):
            with self.assertRaises(ValueError):
                self.link.dispatch("/quest", {**request, **extra})
        self.world.send.assert_not_called()
        self.packet(4)
        self.link.dispatch("/quest", request)
        with self.assertRaises(ValueError):
            self.link.dispatch("/quest", request)
        self.world.send.assert_called_once_with(70, struct.pack("!BIIB", 1, 9, 1, 0))

    def test_inconsistent_phase_or_stale_session_is_not_visible(self):
        for args in (dict(phase=6), dict(phase=4, status=3), dict(phase=5, status=1),
                     dict(phase=4, nonce=8), dict(phase=5, seq=2), dict(phase=4, height=float("inf"))):
            self.packet(**args)
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/quest", dict(sequence=1, action="journal"))
        self.assertEqual(self.link.quest_id, 0)
        self.packet(2)
        legacy = self.link.dispatch("/quest", dict(sequence=1, action="journal"))
        self.assertEqual(legacy["phase"], "completed")
        self.assertNotIn("first_victory", legacy)
