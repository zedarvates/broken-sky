import struct
import unittest
from unittest.mock import Mock
from .crypt import ROW, command, snapshot
from .world import ProtocolError, WEST_FIELD, World
from .gateway import Link


def frame(copy=7, rows=()):
    return struct.pack("!BQQQB", 0xe6, 9, 1, copy, len(rows)) + b"".join(ROW.pack(*r) for r in rows)


class CryptTest(unittest.TestCase):
    def setUp(self):
        self.world = World(Mock())
        self.world.runtime = 9
        self.world.character = 8
        self.world.zone = WEST_FIELD
        self.world.send = Mock()
        self.world.receive = Mock()
        self.view = frame(rows=[(9, 0, 0, 0, 30, 30, 0), (15, 2, 1, 0, 21, 100, 0)])

    def test_enter_requires_group(self):
        self.world.receive.return_value = frame(0)
        self.world.party = lambda: {"members": []}
        self.assertEqual(command(self.world, {"action":"enter"})["status"], "party")
        self.world.send.assert_called_once()

    def test_malformed(self):
        for data in [b"", self.view[:-1], self.view+b"x", frame(rows=[(8, 1, float("nan"), 0, 1, 1, 1)]),
                     frame(rows=[(8, 2, 0, 0, 11, 10, 0)]), frame(0, [(8, 1, 0, 0, 1, 1, 0)])]:
            self.world.receive.return_value = data
            with self.assertRaises(ProtocolError):
                snapshot(self.world)

    def test_target_and_sequence(self):
        link = Link(self.world)
        self.world.receive.return_value = self.view
        for seq, target in enumerate(["9", "42", "15"], 1):
            body = dict(action="attack", target=target, sequence=seq)
            link.dispatch("/crypt", body)
            with self.assertRaises(ValueError):
                link.dispatch("/crypt", body)
        self.assertEqual([c.args for c in self.world.send.call_args_list if c.args[0]==40],
                         [(40, struct.pack("!QI",15,0))])

    def test_reward_bound_to_copy(self):
        self.world.receive.return_value = self.view
        for instance, status in [(6,"inside"),(7,"cleared")]:
            self.world.crypt_reward = (instance,5,20)
            self.assertEqual(command(self.world, {"action":"poll"})["status"],status)

    def test_direction(self):
        self.world.receive.return_value = self.view
        command(self.world, {"action":"move","direction":0})
        self.world.send.assert_called_with(30, struct.pack("!fff",.28,0,0))
        with self.assertRaises(ValueError):
            command(self.world, {"action":"move","direction":-1})

    def test_exit_verification(self):
        self.world.receive.side_effect = [self.view, b"\x01", self.view]
        with self.assertRaises(ProtocolError):
            command(self.world, {"action":"leave"})

    def test_return_progression_uses_server_level_and_remainder(self):
        # The clear notification covers the dungeon reward only. Kill bonuses
        # can put the hero over 100 XP before the next West Field input.
        link = Link(self.world)
        self.world.crypt_reward = (7, 5, 20)
        self.world.receive.side_effect = [self.view, b"\x01", frame(0)]
        reply = link.dispatch("/crypt", dict(sequence=1, action="leave"))
        self.assertEqual(reply["status"], "outside")

        def ack(seq, level, xp, cost, maximum):
            return (struct.pack("!BBIIfff", 5, 0, self.world.nonce, seq, 0, 0, 0)
                    + struct.pack("!QBB", self.world.runtime, 0, 0)
                    + struct.pack("!IIIQII", maximum, maximum, level, xp, cost, 25))

        self.world.receive.side_effect = [ack(1, 2, 20, 150, 120), ack(2, 1, 120, 100, 100)]
        state = link.dispatch("/input", dict(sequence=1, dx=0, dz=0))
        self.assertEqual(state["vitals"], dict(level=2, xp="20", xp_to_next=150,
                                               hp=120, maximum=120, max_level=25))
        with self.assertRaisesRegex(ProtocolError, "Invalid player progression"):
            link.dispatch("/input", dict(sequence=2, dx=0, dz=0))
        self.assertEqual(link.snapshot()["vitals"], state["vitals"])
