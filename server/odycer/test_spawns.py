import struct
import unittest
from unittest.mock import Mock, patch

from .catalog import read_catalog
from .creatures import monster_templates
from .gateway import Link
from .world import ProtocolError, WEST_FIELD, World, population


def creature(actor=4, kind=1, hp=50, maximum=50, level=2, x=-81):
    return struct.pack("!QBfffIIH", actor, kind, x, 1.65, 145, hp, maximum, level)


def frame(*rows):
    npc = struct.pack("!QBfffB", 3, 0, 0, -0.03, 1, 5) + b"Hegga"
    return struct.pack("!QB", 1, 1) + npc + bytes([len(rows)]) + b"".join(rows)


class SpawnTests(unittest.TestCase):
    def test_authored_camp(self):
        source = read_catalog()
        docs = monster_templates(source)
        self.assertEqual(docs["broken_sky_creatures.json"]["version"], 2)
        profile = docs["templates/monsters/bs_cr_driftstone.json"]["broken_sky"]
        self.assertEqual((profile["aggro_radius_cm"], profile["leash_cm"]), (800, 3000))
        camp, = [c for c in profile["camps"] if c["place"] == "pl_west_field"]
        self.assertEqual((camp["x"], camp["z"], camp["count"]), (-81.25, 145, 3))
        stone = source["creatures"]["cr_driftstone"]
        for value in (0, 3001, True):
            stone["aggro_radius_cm"] = value
            with self.assertRaises(ValueError):
                monster_templates(source)

    def test_invalid_identity_and_stats(self):
        for row in (creature(0), creature(1), creature(2), creature(3), creature(kind=2),
                    creature(hp=0), creature(hp=51), creature(level=0), creature(x=float("inf"))):
            with self.assertRaises(ProtocolError):
                population(frame(row), 1, {2}, True)

    def test_exact_framing(self):
        packet = frame(creature(), creature(5), creature(6))
        for n in range(len(packet)):
            with self.assertRaises(ProtocolError):
                population(packet[:n], 1, {}, True)
        for bad in (packet+b"x", frame(creature(), creature()),
                    frame(*(creature(i) for i in range(4, 8)))):
            with self.assertRaises(ProtocolError):
                population(bad, 1, {}, True)
        with self.assertRaises(ProtocolError):
            population(packet, 1, {}, False)

    def test_atomic_replacement_and_removal(self):
        def ack(seq, rows, version=4):
            return struct.pack("!BBIIfff", version, 0, 7, seq, seq, 0, 0) + rows + struct.pack("!II", 85, 100)
        w = Mock(runtime=1, players={1: (), 2: ()}, sequence=0, nonce=7, zone=WEST_FIELD, west_layout=4)
        link = Link(w)
        w.receive.side_effect = [ack(1, frame(creature(2**64-1))), ack(2, frame(creature(3))),
                                 ack(3, frame()[:-1], 2), ack(4, frame())]
        World.move(w, 0, 0)
        w.send.assert_called_once_with(31, struct.pack("!BIIbb", 4, 7, 1, 0, 0))
        self.assertEqual(link.snapshot()["vitals"], dict(hp=85, maximum=100))
        for _ in range(2):
            with self.assertRaises(ProtocolError):
                World.move(w, 0, 0)
            self.assertEqual(w.position[0], 1)
            self.assertEqual(link.snapshot()["creatures"][0]["actor"], str(2**64-1))
        World.move(w, 0, 0)
        self.assertEqual(link.snapshot()["creatures"], [])
        self.assertEqual(w.npcs[0]["actor"], "3")

    def test_vitals_reject_incomplete_or_impossible_snapshots(self):
        w = Mock(runtime=1, players={}, sequence=0, nonce=7, zone=WEST_FIELD, west_layout=4)
        link = Link(w)
        for seq, suffix in enumerate((struct.pack("!II", 0, 100), b"", bytes(8),
                                      struct.pack("!II", 101, 100), bytes(7)), 1):
            w.receive.return_value = struct.pack("!BBIIfff", 4, 0, 7, seq, seq, 0, 0) + frame() + suffix
            if seq == 1:
                World.move(w, 0, 0)
            else:
                with self.assertRaises(ProtocolError):
                    World.move(w, 0, 0)
            self.assertEqual(link.snapshot()["vitals"], dict(hp=0, maximum=100))
            self.assertEqual(w.position[0], 1)
        with self.assertRaises(ValueError):
            link.dispatch("/input", dict(sequence=1, dx=0, dz=0, vitals=dict(hp=100)))

    def test_bad_operator_layout_fails_before_selection(self):
        w = Mock(runtime=0)
        with patch.dict("os.environ", BS_ODYCER_WEST_LAYOUT="3"), self.assertRaises(ProtocolError):
            World.enter(w, 1, WEST_FIELD)
        w.list_characters.assert_not_called()
        w.send.assert_not_called()

    def test_blocked_move_still_refreshes_progress(self):
        w = Mock(runtime=1, players={}, sequence=0, nonce=7, zone=WEST_FIELD, west_layout=5)
        w.receive.return_value = (struct.pack("!BBIIfff", 5, 2, 7, 1, 0, 0, 0)
                                  + frame() + struct.pack("!IIIQII", 120, 120, 2, 6, 150, 25))
        self.assertEqual(World.move(w, 1, 0), 2)
        self.assertEqual(w.vitals, dict(hp=120, maximum=120, level=2, xp="6", xp_to_next=150, max_level=25))

    def test_owner_progression_from_ack_only(self):
        w = Mock(runtime=1, players={1: (), 2: (1, 0, 0)}, sequence=0, nonce=7,
                 zone=WEST_FIELD, west_layout=5)
        link = Link(w)
        for seq, (level, xp, cost, cap) in enumerate(((1, 99, 100, 25), (2, 6, 150, 25),
                                                     (25, 0, 0, 25), (1, 2**60+1, 0, 0)), 1):
            w.receive.return_value = (struct.pack("!BBIIfff", 5, 0, 7, seq, seq, 0, 0)
                                      + frame(creature()) + struct.pack("!IIIQII", 85, 100, level, xp, cost, cap))
            World.move(w, 0, 0)
            w.send.assert_called_with(31, struct.pack("!BIIbb", 5, 7, seq, 0, 0))
            state = link.snapshot()
            self.assertEqual(state["vitals"], dict(hp=85, maximum=100, level=level, xp=str(xp),
                                                    xp_to_next=cost, max_level=cap))
            self.assertEqual(state["peers"], [dict(actor="2", position=(1, 0, 0))])
        for key in ("level", "xp", "xp_to_next", "max_level", "west_layout"):
            with self.assertRaises(ValueError):
                link.dispatch("/input", dict(sequence=1, dx=0, dz=0, **{key: 1}))
        self.assertEqual(w.send.call_count, 4)

    def test_bad_progression_preserves_entire_snapshot(self):
        w = Mock(runtime=1, players={}, sequence=0, nonce=7, zone=WEST_FIELD, west_layout=5)
        w.position, w.vitals, w.npcs, w.creatures = (1, 2, 3), {"hp": 42}, [], []
        good = struct.pack("!IQII", 2, 6, 150, 25)
        invalid = [good[:i] for i in range(len(good))] + [good + b"x"]
        invalid.extend(struct.pack("!IQII", *values) for values in (
            (0, 0, 100, 25), (26, 0, 0, 25), (1, 100, 100, 25), (1, 0, 0, 25),
            (25, 1, 0, 25), (25, 0, 10, 25), (1, 0, 100, 0)))
        for seq, tail in enumerate(invalid, 1):
            w.receive.return_value = (struct.pack("!BBIIfff", 5, 0, 7, seq, 9, 0, 0)
                                      + frame(creature()) + struct.pack("!II", 0, 100) + tail)
            with self.assertRaises(ProtocolError):
                World.move(w, 0, 0)
            self.assertEqual((w.position, w.vitals, w.npcs, w.creatures), ((1, 2, 3), {"hp": 42}, [], []))
