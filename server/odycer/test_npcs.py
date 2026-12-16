import struct
import unittest
from unittest.mock import Mock

from .gateway import Link
from .quest import REPLY
from .world import ProtocolError, World, contacts


def row(uid=3, role=0, name=b"Hegga", height=-0.03):
    return struct.pack("!QBfffB", uid, role, 0, height, 1, len(name)) + name


def snapshot(*rows, owner=1):
    return struct.pack("!QB", owner, len(rows)) + b"".join(rows)


class ContactTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, players={1: (), 2: ()}, sequence=0,
                          nonce=7, zone="grid", npcs=[])
        self.link = Link(self.world)

    def test_strict_framing(self):
        packet = snapshot(row(), row(2**64-1, 1, b"Maera"))
        self.assertEqual(contacts(packet, 1, {})[1]["actor"], str(2**64-1))
        for size in range(len(packet)):
            with self.assertRaises(ProtocolError):
                contacts(packet[:size], 1, {})
        for data in (packet+b"x", snapshot(owner=2), snapshot(row(), row(), row()),
                     snapshot(row(), row(4)), snapshot(row(), row(3, 1))):
            with self.assertRaises(ProtocolError):
                contacts(data, 1, {})

    def test_bad_rows(self):
        for data in (row(0), row(1), row(2), row(role=2), row(height=float("nan")),
                     row(name=b""), row(name=b"x"*65), row(name=b"\xff"), row(name=b"\n")):
            with self.assertRaises(ProtocolError):
                contacts(snapshot(data), 1, self.world.players)

    def test_full_replacement_only_on_valid_ack(self):
        def ack(seq, payload, version=2):
            return struct.pack("!BBIIfff", version, 0, 7, seq, seq, 0, 0) + payload
        w = self.world
        w.receive.side_effect = [ack(1, snapshot(row())), ack(2, snapshot(row(2))),
                                 ack(3, b"", 1), ack(4, snapshot())]
        World.move(w, 0, 0)
        w.send.assert_called_once_with(31, struct.pack("!BIIbb", 2, 7, 1, 0, 0))
        for _ in range(2):
            with self.assertRaises(ProtocolError):
                World.move(w, 0, 0)
            self.assertEqual(w.position[0], 1)
            self.assertEqual(self.link.snapshot()["npcs"][0]["actor"], "3")
        World.move(w, 0, 0)
        self.assertEqual(w.npcs, [])

    def test_dialogue_requires_canonical_id(self):
        for fields in ({}, {"npc": "3", "xp": 1}, {"npc": "3", "action": "journal"},
                       *({"npc": v} for v in (None, 3, True, "0", "03", "-1", str(2**64)))):
            with self.assertRaises(ValueError):
                self.link.dispatch("/quest", {"sequence": 1, "action": "accept", **fields})
        self.world.send.assert_not_called()
        self.world.receive.return_value = REPLY.pack(2, 6, 0, 7, 1, 0, 1, 1, 0, 0, 0, 0) + bytes(4)
        result = self.link.dispatch("/quest", dict(sequence=1, action="accept", npc="4"))
        self.assertEqual(result["result"], "wrong_contact")
        self.world.send.assert_called_once_with(70, struct.pack("!BIIBQ", 2, 7, 1, 1, 4))
