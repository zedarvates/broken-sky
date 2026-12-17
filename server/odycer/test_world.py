import struct
import unittest
from unittest.mock import patch

from .test_bridge import Stream as LoginStream, frame, HELLO, SUCCESS
from .world import ProtocolError, World, characters


class Stream(LoginStream):
    def settimeout(self, seconds):
        assert 0 < seconds <= 30

    def close(self):
        self.data.close()


def snapshot(entries, generation=1, nonce=8):
    head = struct.pack("!BBQIQH", 1, 9, 10, nonce, generation, len(entries))
    return head + b"".join(struct.pack("!Qfff", *entry) for entry in entries)


class WorldTests(unittest.TestCase):
    def setUp(self):
        self.stream = Stream(b"")
        self.session = World(self.stream)
        self.session.nonce = 8
        self.session.runtime = 10
        self.record = struct.pack("!Q", 61) + b"\x03Ada\x05human\x07warrior" + struct.pack("!I", 7)

    def test_roster_is_atomic_and_scoped(self):
        one = (10, 0, 0, 0)
        two = (11, 1, 2, 3)
        self.assertTrue(self.session.roster(snapshot([one, two])))
        self.assertFalse(self.session.roster(snapshot([one])))
        self.assertFalse(self.session.roster(snapshot([one], 2, 9)))
        for data in (snapshot([two], 2), snapshot([one, one], 2), snapshot([one], 2)[:-1],
                     snapshot([one, (11, 0, float("nan"), 0)], 2)):
            with self.assertRaises(ProtocolError):
                self.session.roster(data)
        self.assertEqual(self.session.players[11], (1, 2, 3))
        self.assertTrue(self.session.roster(snapshot([one], 2)))
        self.assertNotIn(11, self.session.players)
        self.assertEqual(self.stream.requests, [frame(587, struct.pack("!BQI", 1, 10, 8))])

    def test_character_wire(self):
        self.assertEqual(characters(b"\0\0"), {})
        self.assertEqual(characters(b"\0\1" + self.record)[61],
                         dict(name="Ada", race="human", level=7, **{"class": "warrior"}))
        for data in (b"", b"\0\0x", b"\0\1" + self.record[:-1], b"\0\2" + self.record * 2):
            with self.assertRaises(ProtocolError):
                characters(data)

    def test_unowned_selection_not_sent(self):
        stream = Stream(frame(23, b"\0\1" + self.record))
        with self.assertRaises(ValueError):
            World(stream).enter(62)
        self.assertEqual(stream.requests, [frame(23, b"")])

    def test_grid_selection_requires_exact_ack_before_spawn(self):
        uid = struct.pack("!Q", 61)
        selection = uid + bytes([2]) + bytes.fromhex("ab"*32)
        old = uid + bytes(20) + struct.pack("!Q", 10)
        for ack in (old, selection[:-1], uid + bytes([5]), bytes(8) + selection[8:],
                    selection[:-1] + bytes([0])):
            stream = Stream(frame(23, b"\0\1" + self.record) + frame(22, ack))
            world = World(stream)
            with self.assertRaises(ProtocolError):
                world.enter(61, "ab"*32)
            self.assertEqual(stream.requests, [frame(23, b""), frame(22, selection)])
            self.assertEqual(world.runtime, 0)
            self.assertIsNone(world.zone)

    def test_missing_grid_uses_flat_selection_only(self):
        uid = struct.pack("!Q", 61)
        stream = Stream(frame(23, b"\0\1" + self.record) + frame(22, uid + bytes([5])))
        with self.assertRaises(ProtocolError):
            World(stream).enter(61)
        self.assertEqual(stream.requests, [frame(23, b""), frame(22, uid)])

    def test_reject_invalid_digest_before_contacting_server(self):
        for bad in (False, 1, [], "a"*63, "0"*65, "AB"*32, "zz"*32):
            with self.assertRaises(ValueError):
                World(self.stream).enter(61, bad)
        self.assertEqual(self.stream.requests, [])

    def test_directions_only_and_confirmed_state(self):
        for x in (-2, 1.0, False, 2, 0.1):
            with self.assertRaises(ValueError):
                self.session.move(x, 0)
        self.assertEqual(self.stream.requests, [])
        self.stream.data = Stream(
            frame(587, snapshot([(10, 7, 0, 8), (11, 1, 2, 3)])) +
            frame(31, struct.pack("!BBIIfff", 1, 0, 8, 1, 7.25, 0, 8))
        ).data
        self.assertEqual(self.session.move(1, -1), 0)
        self.assertEqual(self.stream.requests[0], frame(31, struct.pack("!BIIbb", 1, 8, 1, 1, -1)))
        self.assertEqual(self.session.position, (7.25, 0, 8))
        self.assertIn(11, self.session.players)

    def test_old_ack_does_not_change_position(self):
        self.session.position = (1, 0, 2)
        self.stream.data = Stream(frame(31, struct.pack("!BBIIfff", 1, 0, 8, 0, 99, 0, 8))).data
        with self.assertRaises(ProtocolError):
            self.session.move(1, 0)
        self.assertEqual(self.session.position, (1, 0, 2))

    def test_disconnect_sent_once_for_active_actor(self):
        self.session.close()
        self.session.close()
        self.assertEqual(self.stream.requests, [frame(3, b"")])
        self.assertTrue(self.stream.data.closed)
        with self.assertRaises(ValueError):
            self.session.move(1, 0)

    def test_close_before_admission_sends_nothing(self):
        stream = Stream(b"")
        World(stream).close()
        self.assertEqual(stream.requests, [])
        self.assertTrue(stream.data.closed)

    def test_login_does_not_return_or_store_bearer_tokens(self):
        class Connection(Stream):
            def __enter__(self):
                return self

            def __exit__(self, *exc):
                pass

        prefix = struct.pack("!BQ", 1, 42)
        login = Connection(HELLO + frame(11, SUCCESS))
        game = Connection(frame(2, prefix + b"\0\0") + frame(95, b"a" * 64) +
                          frame(14, prefix + bytes(40)))
        with patch("server.odycer.world._connect", side_effect=[login, game]):
            from types import SimpleNamespace
            provider = SimpleNamespace(host="localhost", port=1, game_host="localhost", game_port=2)
            session = World.connect(provider, "Ada", "sample", b"a" * 32)
        self.assertEqual(game.requests[1], frame(13, b"\0\3jwt"))
        self.assertNotIn(b"jwt", vars(session).values())
        self.assertEqual(session.runtime, 0)
        session.close()
        session.close()
        self.assertEqual(game.requests[2:], [frame(3, b"")])
        self.assertTrue(game.data.closed)
