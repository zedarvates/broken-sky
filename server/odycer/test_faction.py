import struct
import unittest

from .gateway import Gateway, Link
from .world import ProtocolError, World, faction_sync


def frame(payload):
    return struct.pack("!IH", 2 + len(payload), 240) + payload


class FactionTests(unittest.TestCase):
    def test_sync_decodes_faction_standing_and_name(self):
        payload = b"\x07village" + struct.pack("!i", -7) + b"Member"
        view = faction_sync(payload)
        self.assertEqual(view["faction"], "village")
        self.assertEqual(view["standing"], -7)
        self.assertEqual(view["name"], "Member")

    def test_sync_rejects_malformed_packets(self):
        for data in (
            b"",
            b"\x00",
            b"\x06village",
            b"\x01\xff\x00\x00\x00\x00M",
            b"\x01a\x00\x00\x00\x01\x00",
        ):
            with self.assertRaises(ProtocolError):
                faction_sync(data)

    def test_gateway_faction_route_reads_captured_view(self):
        self.assertIn("/uo/faction", Gateway.paths)
        calls = []

        class FakeWorld:
            runtime = 10

            def faction(self):
                calls.append("faction")
                return {"faction": "village", "standing": -7, "name": "Member"}

        link = Link(FakeWorld())
        self.assertEqual(
            link.dispatch("/faction", {"session": "x"}),
            {"faction": "village", "standing": -7, "name": "Member"},
        )
        self.assertEqual(calls, ["faction"])
        with self.assertRaises(ValueError):
            link.dispatch("/faction", {"session": "x", "target": "1"})
        link.world.runtime = 0
        with self.assertRaises(ValueError):
            link.dispatch("/faction", {"session": "x"})

    def test_receive_captures_standing_sync(self):
        session = World.__new__(World)
        session.runtime = 10
        session.faction_view = None
        session.zone = None
        session.players = {}
        session.npcs = []
        session.creatures = []

        class Stream:
            def __init__(self, data):
                self.data = __import__("io").BytesIO(data)

            def settimeout(self, seconds):
                pass

            def recv(self, size):
                return self.data.read(size)

        payload = b"\x07village" + struct.pack("!i", -7) + b"Member"
        data = frame(payload) + struct.pack("!IH", 4, 999) + b"xx"
        session.stream = Stream(data)
        self.assertEqual(session.receive(999, 1), b"xx")
        self.assertEqual(session.faction_view, {"faction": "village", "standing": -7, "name": "Member"})

    def test_receive_captures_standing_sync_before_runtime(self):
        session = World.__new__(World)
        session.runtime = 0
        session.faction_view = None
        session.zone = None
        session.players = {}
        session.npcs = []
        session.creatures = []

        class Stream:
            def __init__(self, data):
                self.data = __import__("io").BytesIO(data)

            def settimeout(self, seconds):
                pass

            def recv(self, size):
                return self.data.read(size)

        payload = b"\x07village" + struct.pack("!i", -7) + b"Member"
        data = frame(payload) + struct.pack("!IH", 4, 999) + b"xx"
        session.stream = Stream(data)
        self.assertEqual(session.receive(999, 1), b"xx")
        self.assertEqual(session.faction_view, {"faction": "village", "standing": -7, "name": "Member"})


if __name__ == "__main__":
    unittest.main()
