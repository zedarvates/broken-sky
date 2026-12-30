import struct
import unittest

from .gateway import Gateway, Link
from .world import ProtocolError, World, party_snapshot


def snapshot(revision=4, viewer=10, party=7, leader=10, rights=7, members=((10, 0, 11), (11, 1, 0))):
    head = struct.pack("!BQQIQBB", 1, revision, viewer, party, leader, rights, len(members))
    rows = b""
    for uid, role, flags in members:
        row = struct.pack("!QBB", uid, role, flags) + bytes(20)
        if flags & 2:
            row = row[:10] + struct.pack("!II", 100, 120) + row[18:]
        rows += row
    return head + rows


class PartyTests(unittest.TestCase):
    def test_snapshot_decodes_header_and_members(self):
        view = party_snapshot(snapshot())
        self.assertEqual(view["revision"], 4)
        self.assertEqual(view["viewer"], "10")
        self.assertEqual(view["leader"], str(10))
        self.assertEqual(view["rights"], 7)
        self.assertEqual([m["id"] for m in view["members"]], ["10", "11"])
        self.assertTrue(view["members"][0]["online"])
        self.assertFalse(view["members"][1]["online"])
        self.assertEqual(view["members"][0]["hp"], 100)
        self.assertEqual(view["members"][0]["hp_max"], 120)

    def test_snapshot_rejects_malformed_packets(self):
        for data in (b"", bytes(31), snapshot()[:-1], snapshot(members=((10, 0, 0), (10, 1, 0)))):
            with self.assertRaises(ProtocolError):
                party_snapshot(data)

    def test_gateway_routes_and_sequence(self):
        self.assertTrue(all(path in Gateway.paths for path in (
            "/uo/party", "/uo/party/invite", "/uo/party/accept", "/uo/party/leave")))
        calls = []

        class FakeWorld:
            runtime = 10

            def party(self):
                calls.append("party")
                return {"revision": 4}

            def party_invite(self, target):
                calls.append(("invite", target))
                return {"revision": 5}

            def party_accept(self):
                calls.append("accept")
                return {"revision": 6}

            def party_leave(self):
                calls.append("leave")
                return {"revision": 7}

        link = Link(FakeWorld())
        self.assertEqual(link.dispatch("/party", {"session": "x", "sequence": 1}), {"revision": 4})
        self.assertEqual(link.dispatch("/party/invite", {"session": "x", "sequence": 2, "target": "11"}), {"revision": 5})
        self.assertEqual(link.dispatch("/party/accept", {"session": "x", "sequence": 3}), {"revision": 6})
        self.assertEqual(link.dispatch("/party/leave", {"session": "x", "sequence": 4}), {"revision": 7})
        self.assertEqual(calls, ["party", ("invite", 11), "accept", "leave"])
        for body in ({"session": "x", "sequence": 4}, {"session": "x", "sequence": 1}):
            with self.assertRaises(ValueError):
                link.dispatch("/party", body)

    def test_world_captures_unsolicited_snapshot(self):
        session = World.__new__(World)
        session.runtime = 10
        session.party_view = None
        session.party_revision = 0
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

        data = snapshot(revision=9)
        frame = struct.pack("!IH", 2 + len(data), 212) + data
        session.stream = Stream(frame + struct.pack("!IH", 4, 999) + b"xx")
        self.assertEqual(session.receive(999, 1), b"xx")
        self.assertEqual(session.party_view["revision"], 9)
        self.assertEqual(session.party_revision, 9)

    def test_party_poll_returns_current_view_without_revision_bump(self):
        session = World.__new__(World)
        session.runtime = 10
        session.party_view = None
        session.party_revision = 1
        session.zone = None
        session.players = {}
        session.npcs = []
        session.creatures = []

        class Stream:
            def __init__(self, frame):
                self.data = __import__("io").BytesIO(frame)
                self.sent = 0

            def settimeout(self, seconds):
                pass

            def sendall(self, data):
                self.sent += 1
                if data[4:6] == b"\x00\x09":
                    self.data = __import__("io").BytesIO(self.data.read() + struct.pack("!IH", 18, 9)
                                                        + data[6:] + bytes(8))

            def recv(self, size):
                return self.data.read(size)

        data = snapshot(revision=1)
        frame = struct.pack("!IH", 2 + len(data), 212) + data
        session.stream = Stream(frame)
        view = session.party()
        self.assertEqual(view["revision"], 1)
        self.assertEqual(session.stream.sent, 2)


if __name__ == "__main__":
    unittest.main()
