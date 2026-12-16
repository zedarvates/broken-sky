import unittest
from unittest.mock import Mock

from .gateway import Link
from .quest import REPLY
from .world import ProtocolError


class QuestTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=30, nonce=9, zone=None)
        self.link = Link(self.world)

    def answer(self, status=0, phase=1, nonce=9, seq=1, x=152.5):
        self.world.receive.return_value = REPLY.pack(
            1, status, phase, nonce, seq, x, -43.75, 1, 55, 2**60+1, 1, 2)

    def test_grid_elevation_is_required_and_finite(self):
        import struct
        self.world.zone = "a"*64
        self.answer()
        flat = self.world.receive.return_value
        packet = bytes([2]) + flat[1:]
        body = {"sequence": 1, "action": "journal"}
        for bad in (flat, packet, flat + bytes(4), packet + struct.pack("!f", float("nan"))):
            self.world.receive.return_value = bad
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/quest", body)
        self.world.receive.return_value = packet + struct.pack("!f", 2.77)
        self.assertAlmostEqual(self.link.dispatch("/quest", body)["height"], 2.77, places=5)

    def test_scoped_intent_and_replay(self):
        self.answer()
        body = {"sequence": 1, "action": "accept"}
        reply = self.link.dispatch("/quest", body)
        self.world.send.assert_called_once_with(70, bytes.fromhex("01 00000009 00000001 01"))
        self.assertEqual(reply["target"], "Maera")
        self.assertEqual(reply["point"], [152.5, -43.75])
        self.assertEqual(reply["silver"], "1152921504606846977")
        with self.assertRaises(ValueError):
            self.link.dispatch("/quest", body)
        self.world.send.assert_called_once()

    def test_no_client_target_or_award(self):
        for extra in ({"action": "complete"}, {"target": "Maera"}, {"xp": 55}, {"x": 1},
                      {"sequence": True}, {"action": []}, {"quantity": 1}, {"sequence": 0}):
            with self.assertRaises(ValueError):
                self.link.dispatch("/quest", {"sequence": 1, "action": "talk", **extra})
        self.world.send.assert_not_called()

    def test_invalid_reply(self):
        for args in (dict(seq=2), dict(nonce=1), dict(phase=4), dict(status=9), dict(x=float("nan"))):
            self.answer(**args)
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/quest", {"sequence": 1, "action": "journal"})
        self.assertEqual(self.link.quest_id, 0)

    def test_failed_intent_and_missing_catalog(self):
        self.answer(status=3)
        reply = self.link.dispatch("/quest", {"sequence": 1, "action": "talk"})
        self.assertEqual(reply["result"], "out_of_range")
        self.answer(status=5, seq=2)
        self.assertEqual(self.link.dispatch("/quest", {"sequence": 2, "action": "journal"}),
                         {"sequence": 2, "result": "not_installed"})
