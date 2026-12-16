import unittest
from unittest.mock import Mock

from .catalog import read_catalog
from .combat import REPLY, REQUEST, hew
from .creatures import knight_hew
from .gateway import Link
from .world import ProtocolError, WEST_FIELD


class CombatTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=7, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.intent = dict(sequence=1, skill="sk_hew", target="9")

    def test_authored_skill(self):
        source = read_catalog()
        self.assertEqual(knight_hew(source), dict(damage=[9, 12], range_cm=250,
                                                   cooldown_ms=1000, min_level=1))
        source["classes"]["cl_knight"]["skills"][0]["power"]["damage"] = [12, 9]
        with self.assertRaises(ValueError):
            knight_hew(source)

    def test_intent_only(self):
        for extra in (dict(skill="other"), dict(hp=0), dict(damage=8), dict(xp=15),
                      dict(position=[0, 0, 0]), dict(sequence=True), dict(sequence=2**31),
                      *(dict(target=v) for v in (9, False, "09", "0", str(2**64)))):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", {**self.intent, **extra})
        self.world.zone = None
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.world.send.assert_not_called()

    def test_refusal_consumes_sequence(self):
        self.world.receive.return_value = REPLY.pack(1, 7, 1, 9, 6, 0, 0, 0)
        self.assertEqual(self.link.dispatch("/attack", self.intent),
                         dict(sequence=1, target="9", result="cooldown"))
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.world.send.assert_called_once_with(40, REQUEST.pack(1, 7, 1, 9))

    def test_confirmed_kill(self):
        self.world.receive.return_value = REPLY.pack(1, 7, 1, 9, 7, 3, 0, 15)
        self.assertEqual(self.link.dispatch("/attack", self.intent),
                         dict(sequence=1, target="9", result="defeated", damage=3, hp=0, xp="15"))

    def test_pickup_intent_and_replay(self):
        intent = dict(sequence=1, target="9")
        for field in ("item", "quantity", "gold", "death", "position", "owner", "skill"):
            with self.assertRaises(ValueError):
                self.link.dispatch("/loot", dict(intent, **{field: 1}))
        request = REQUEST.pack(2, 7, 1, 9)
        self.world.receive.return_value = request + bytes([8])
        self.assertEqual(self.link.dispatch("/loot", intent), dict(intent, result="not_owner"))
        with self.assertRaises(ValueError):
            self.link.dispatch("/loot", intent)
        self.world.send.assert_called_once_with(40, request)

    def test_pickup_rejects_mismatched_results(self):
        request = REQUEST.pack(2, 7, 1, 9)
        for packet in (request, request + bytes([9]), request + bytes(2),
                       REQUEST.pack(1, 7, 1, 9) + bytes(1), REQUEST.pack(2, 7, 1, 8) + bytes(1)):
            self.world.receive.return_value = packet
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/loot", dict(sequence=1, target="9"))

    def test_invalid_reply(self):
        good = REPLY.pack(1, 7, 1, 9, 0, 10, 40, 0)
        for packet in (good[:-1], good+b"x", REPLY.pack(1, 7, 1, 8, 0, 10, 40, 0),
                       REPLY.pack(1, 6, 1, 9, 0, 10, 40, 0), REPLY.pack(1, 7, 2, 9, 0, 10, 40, 0),
                       REPLY.pack(1, 7, 1, 9, 7, 10, 40, 0), REPLY.pack(1, 7, 1, 9, 0, 10, 0, 0),
                       REPLY.pack(1, 7, 1, 9, 3, 0, 0, 15), REPLY.pack(1, 7, 1, 9, 8, 0, 0, 0)):
            self.world.receive.return_value = packet
            with self.assertRaises(ProtocolError):
                hew(self.world, 1, "9")
