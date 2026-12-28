"""Private West Field transit. Synthetic TLS frames only, no account writes."""
import inspect
import struct
import unittest

from .gateway import Link
from .test_bridge import frame
from .test_world import Stream
from .transit import intent, split, TRAILER
from .world import ProtocolError, WEST_FIELD, World


FLYING = bytes([1, 0, 7, 1, 3, 1, 46, 224, 2, 1, 54, 176, 19, 136]) + struct.pack("!Q", 2**63+1)


class TransitTests(unittest.TestCase):
    def test_only_destination(self):
        for v in (True, None, "1", 1.0, -1, 4):
            with self.assertRaises(ValueError):
                intent(6, v, 0, 0)
        for args in ((5, 1, 0, 0, 2), (6, 2, -1, 0, 1), (6, 1, 0, 1, 2),
                     (6, 2, 0, 0, 2), (6, 2, 0, 0, 0), (6, 0, 0, 0, 1), (6, 2, 0, 0, True)):
            with self.assertRaises(ValueError):
                intent(*args)
        self.assertEqual(intent(5, 0, 1, 0), b"")
        self.assertEqual(intent(6, 2, 0, 0, 1), bytes([2, 1]))

    def test_strict_trailer(self):
        head, state = split(b"abc" + FLYING)
        self.assertEqual(state["silver"], str(2**63+1))
        self.assertEqual((head, state["left"], state["target"]), (b"abc", 12000, 3))
        for index, value in ((0, 0), (1, 1), (2, 5), (3, 0), (4, 1), (5, 3), (6, 255), (8, 0)):
            with self.assertRaises(ProtocolError):
                split(FLYING[:index] + bytes([value]) + FLYING[index+1:])
        with self.assertRaises(ProtocolError):
            split(FLYING[1:])


@unittest.skipUnless("destination" in inspect.signature(World.move).parameters,
                     "Requires West Field layout 6 integration")
class LayoutTests(unittest.TestCase):
    def link(self, owner, response):
        world = World(Stream(response))
        world.runtime, world.nonce, world.zone, world.west_layout = owner, 8, WEST_FIELD, 6
        world.generation = 1
        world.transit = dict(post=1, kind=0)
        return Link(world)

    def ack(self, owner, seq, x, tail, nonce=8):
        data = struct.pack("!BBIIfffQBBII", 6, 0, nonce, seq, x, 20, -10, owner, 0, 0, 50, 60)
        return frame(31, data + struct.pack("!IQII", 2, 8, 100, 20) + tail)

    def test_two_players_distinct_views_and_no_replay(self):
        idle = TRAILER.pack(0, 3, 4, 0, 0, 0, 0, 2, 1, 14000, 5000, 5)
        roster = struct.pack("!BBQIQH", 2, 9, 11, 8, 2, 2)
        roster += struct.pack("!QfffBQfffB", 10, 72, 20, -10, 1, 11, 165, 0, -23, 0)
        a = self.link(10, self.ack(10, 1, 72, FLYING))
        b = self.link(11, frame(587, roster) + self.ack(11, 1, 165, idle))
        move = dict(sequence=1, dx=0, dz=0)
        reply = a.dispatch("/input", dict(move, destination=3, boarding=1))
        other = b.dispatch("/input", move)
        self.assertEqual(a.world.stream.requests, [frame(31, struct.pack("!BIIbbBB", 6, 8, 1, 0, 0, 3, 1))])
        self.assertEqual(other["transit"]["silver"], "5")
        self.assertEqual(reply["vitals"]["level"], 2)
        self.assertEqual(other["peers"], [dict(actor="10", position=reply["position"], mount=1)])
        self.assertEqual(other["transit"]["known"], 4)
        self.assertEqual(other["transit"]["target"], 0)
        with self.assertRaises(ValueError):
            a.dispatch("/input", dict(move, destination=3, boarding=1))
        self.assertEqual(len(a.world.stream.requests), 1)

    def test_bad_reply_does_not_publish(self):
        for nonce, tail in ((7, FLYING), (8, FLYING[:-1]), (8, FLYING + b"x")):
            link = self.link(10, self.ack(10, 1, 72, tail, nonce))
            with self.assertRaises(ProtocolError):
                link.dispatch("/input", dict(sequence=1, dx=0, dz=0))
            self.assertIsNone(link.world.position)
            self.assertEqual(link.world.transit, dict(post=1, kind=0))

    def test_reject_injected_fields_before_send(self):
        link = self.link(10, b"")
        for extra in (dict(fare=0), dict(time=10), dict(mount=1), dict(known=7),
                      dict(destination=True), dict(destination=0), dict(destination=2, boarding=1, dx=1),
                      dict(destination=3, boarding=2), dict(destination=2), dict(boarding=1),
                      dict(destination=3, boarding=1, silver=99)):
            with self.assertRaises(ValueError):
                link.dispatch("/input", dict(dict(sequence=1, dx=0, dz=0), **extra))
        self.assertEqual(link.world.stream.requests, [])


class DuoDriverTests(unittest.TestCase):
    def test_refuse_non_disposable_accounts_before_any_requests(self):
        from .transit_duo import exercise

        def reject(*args, **kwargs):
            self.fail("Unexpected account request")

        with self.assertRaises(ValueError):
            exercise(reject, [], {}, reject)
        hero = dict(actor="1", zone=WEST_FIELD)
        with self.assertRaises(AssertionError):
            exercise(reject, [hero, hero], {}, reject, disposable=True)
        with self.assertRaises(AssertionError):
            exercise(reject, [hero, dict(actor="2", zone="elsewhere")], {}, reject, disposable=True)
