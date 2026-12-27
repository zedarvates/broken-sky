"""Ordered party reads over the real gateway and a deterministic framed stream."""
import io
import struct
import unittest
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
        view = self.request("/uo/party/leave", [(212, snapshot(revision=7)), (212, empty), (253, bytes(10))])
        self.assertEqual(self.stream.sent, [211, 212, 254])
        self.assertEqual((view["revision"], view["members"]), (8, []))
        self.assertEqual(self.stream.data.read(), b"")

    def test_poll_with_same_revision(self):
        view = self.request("/uo/party", [(212, snapshot()), (212, snapshot()), (253, bytes(10))])
        self.assertEqual((view["revision"], len(view["members"])), (4, 2))

    def test_invalid_fence_does_not_deliver_stale_members(self):
        with self.assertRaises(OSError):
            self.request("/uo/party/leave", [(212, snapshot()), (253, b"")])
        self.assertNotIn(self.key, self.gateway.links)
