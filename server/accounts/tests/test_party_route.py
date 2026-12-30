"""Ordered party reads over the real gateway and a deterministic framed stream."""
import io
import struct
import unittest
from unittest.mock import patch
from types import SimpleNamespace

from accounts.service import AccountGateway
from odycer.gateway import Link
from odycer.test_party import snapshot
from odycer.world import World


class Stream:
    def __init__(self, packets):
        self.sent = []
        self.data = io.BytesIO(b"".join(struct.pack("!IH", 2 + len(data), opcode) + data
                                        for opcode, data in packets))

    def settimeout(self, seconds):
        pass

    def recv(self, size):
        return self.data.read(size)

    def sendall(self, packet):
        self.sent.append(struct.unpack_from("!IH", packet)[1])

    def close(self):
        pass


class PartyRouteTests(unittest.TestCase):
    def setUp(self):
        clock = patch("odycer.world.time.time_ns", return_value=42_000_000)
        clock.start()
        self.addCleanup(clock.stop)
        self.gateway = AccountGateway(SimpleNamespace(game_port=1), "00" * 32)
        self.addCleanup(self.gateway.close)
        self.key = "x" * 43

    def request(self, path, packets):
        self.stream = Stream(packets)
        world = World(self.stream)
        world.runtime = 10
        self.gateway.links[self.key] = Link(world)
        return self.gateway.call(path, {"session": self.key, "sequence": 1}, lambda _: None)

    def test_leave_drains_older_push(self):
        empty = snapshot(revision=8, party=0, leader=0, rights=0, members=())
        with patch("odycer.world.time.sleep") as sleep:
            view = self.request("/uo/party/leave", [(212, snapshot(revision=7)), (212, empty), (9, struct.pack("!QQ", 42, 99))])
        sleep.assert_not_called()
        self.assertEqual(self.stream.sent, [211, 212, 9])
        self.assertEqual((view["revision"], view["members"]), (8, []))
        self.assertEqual(self.stream.data.read(), b"")

    def test_heartbeat_can_overtake_the_snapshot(self):
        view = self.request("/uo/party", [(253, bytes(10)), (212, snapshot()),
                                          (9, struct.pack("!QQ", 42, 100))])
        self.assertEqual(len(view["members"]), 2)
        self.assertEqual(self.stream.sent, [212, 9])

    def test_wrong_clock_echo_does_not_confirm_a_snapshot(self):
        with self.assertRaises(OSError):
            self.request("/uo/party", [(212, snapshot()), (9, struct.pack("!QQ", 41, 100))])
        self.assertNotIn(self.key, self.gateway.links)

    def test_poll_with_same_revision(self):
        view = self.request("/uo/party", [(212, snapshot()), (212, snapshot()), (9, struct.pack("!QQ", 42, 99))])
        self.assertEqual((view["revision"], len(view["members"])), (4, 2))

    def test_invalid_fence_does_not_deliver_stale_members(self):
        with self.assertRaises(OSError):
            self.request("/uo/party/leave", [(212, snapshot()), (9, b"")])
        self.assertNotIn(self.key, self.gateway.links)

    def test_echo_without_new_snapshot_does_not_return_cached_party(self):
        self.stream = Stream([(9, struct.pack("!QQ", 42, 99))])
        world = World(self.stream)
        world.runtime = 10
        world.party_view = {"revision": 8}
        self.gateway.links[self.key] = Link(world)
        with self.assertRaises(OSError):
            self.gateway.call("/uo/party", {"session": self.key, "sequence": 1}, lambda _: None)
        self.assertNotIn(self.key, self.gateway.links)
