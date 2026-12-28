"""Exercise the existing per-session Sky gateway and the exact 512/4 envelope."""
import json
import socket
import struct
import threading
import time
import unittest

from accounts.odycer_market import Gateway
from odycer.bridge import _read
from odycer.gateway import Link
from odycer.housing import _decode
from odycer.world import ProtocolError, WEST_FIELD, World


class HousingTransport(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.gateway.links = {}
        self.clients = []
        for n in (1, 2):
            stream, server = socket.socketpair()
            self.addCleanup(stream.close)
            self.addCleanup(server.close)
            world = World(stream)
            world.runtime, world.nonce, world.zone = 100 + n, 300 + n, WEST_FIELD
            key = str(n) * 43
            self.gateway.links[key] = Link(world)
            self.clients.append((key, world, server))

    def call(self, verb, index=0, **extra):
        key = self.clients[index][0]
        return self.gateway.call("/uo/friends", dict(session=key, ask=1, action="housing." + verb, **extra), lambda _: None)

    def serve(self, index, reply, nonce=None):
        _, world, server = self.clients[index]
        body = struct.pack("!BBI", 1, 0, nonce or world.nonce) + json.dumps(reply).encode()
        server.sendall(struct.pack("!IH", 2 + len(body), 512) + body)

    def test_roundtrip(self):
        for verb, reply in (("door", dict(status="door", x=4, z=0, y=0.25)),
                            ("enter", dict(status="unowned")),
                            ("claim", dict(status="inside", east=0, south=120)),
                            ("north", dict(status="inside", east=0, south=88)),
                            ("leave", dict(status="outside"))):
            for i, (_, world, server) in enumerate(self.clients):
                self.serve(i, reply)
                self.assertEqual(self.call(verb, i), reply)
                request = struct.pack("!BBI", 1, 4, world.nonce) + ("housing." + verb).encode()
                expected = struct.pack("!IH", 2 + len(request), 512) + request
                self.assertEqual(_read(server, len(expected), time.monotonic() + 2), expected)

    def test_furniture_frames_and_full_snapshot(self):
        _, world, server = self.clients[0]
        rows = [[i + 1, i % 21 - 10, i // 21 - 7, i % 4] for i in range(100)]
        for action in ("decor", "place 0 100 -10 7 3", "move 3 55 10 -7 0", "store 4294967295 1"):
            reply = dict(status="decor", result="stale", revision=7, limit=100, items=rows)
            self.serve(0, reply)
            self.assertEqual(self.call(action), reply)
            payload = struct.pack("!BBI", 1, 4, world.nonce) + ("housing." + action).encode()
            frame = struct.pack("!IH", 2 + len(payload), 512) + payload
            self.assertEqual(_read(server, len(frame), time.monotonic() + 2), frame)

    def test_invalid_furniture(self):
        for action in ("decor 1", "move 1 101 0 0 0", "place 1 0 0 0 0", "place 0 1 11 0 0",
                       "store 4294967296 1", "store -1 1", "move 0 1 1 -8 2", "move 0 1 0 0 4",
                       "move 0 1 0 0 2 7", "store 0 01", "store 1 1\n"):
            with self.assertRaises(ValueError):
                self.call(action)
        with self.assertRaises(ValueError):
            self.call("store 0 1", owner=7)
        doc = dict(status="decor", result="ok", revision=3, limit=5, items=[])
        for bad in (dict(items=[[1, 0, 0, 0]] * 2), dict(items=[[1, 0, 0, True]]),
                    dict(items=[[100, 11, 7, 0]]), dict(limit=101), dict(revision=False), dict(result="unknown")):
            with self.assertRaises(ValueError):
                _decode(json.dumps(dict(doc, **bad)))
        self.serve(0, doc)
        with self.assertRaises(ProtocolError):
            self.call("door")

    def test_no_client_target_or_coordinates(self):
        for key in ("owner", "account", "character", "instance", "ticket", "east", "position", "nonce"):
            with self.assertRaises(ValueError):
                self.call("enter", **{key: 1})
        for verb in ("enter 7", "claim\n", "teleport", "north 2"):
            with self.assertRaises(ValueError):
                self.call(verb)
        server = self.clients[0][2]
        server.setblocking(False)
        with self.assertRaises(BlockingIOError):
            server.recv(1)

    def test_house_plan_building_and_landscaping(self):
        plan = dict(status="plan", result="ok", level=1, revision=1, mask=1, theme=0,
                    job=0, seconds=0, duration=100, extensions=True, garden=True, offline=True, helper=False, owner_present=True)
        garden = dict(plan, revision=4, mask=9)
        room = dict(status="inside", guest=False, revision=0, peers=[], area=3, theme=0,
                    plan_revision=4, owner_present=True, east=0, south=120)
        decor = dict(status="decor", result="ok", revision=1, limit=100,
                     items=[[6, 4, 1, 0]], area=3, elsewhere=[1, 2, 3])
        for action, reply in (
                ("plan", plan),
                ("build 1 3", dict(plan, result="started", revision=2, job=3, seconds=100)),
                ("help 2", dict(plan, result="helped", revision=3, job=3, seconds=90)),
                ("room 3", room), ("land 4 2", dict(garden, result="changed", revision=5, theme=2)),
                ("place 0 6 4 1 0 3", decor), ("move 1 6 4 1 1 3", dict(decor, revision=2)),
                ("store 2 6 3", dict(decor, revision=3, items=[])), ("room 1", dict(garden, result="locked"))):
            _, world, server = self.clients[0]
            self.serve(0, reply)
            self.assertEqual(self.call(action), reply)
            payload = struct.pack("!BBI", 1, 4, world.nonce) + ("housing." + action).encode()
            frame = struct.pack("!IH", 2 + len(payload), 512) + payload
            self.assertEqual(_read(server, len(frame), time.monotonic() + 2), frame)

    def test_invalid_plans_rooms_and_duplicate_stock(self):
        for action in ("plan 1", "room 4", "room -1", "build 1 0", "build 1 1 0", "help 1 8",
                       "land 1 3", "build 01 2", "build 0 1", "help 4294967296", "store 1 6 0",
                       "place 0 6 2 4 1 4", "move 0 6 2 4 1 -1"):
            with self.assertRaises(ValueError):
                self.call(action)
        with self.assertRaises(ValueError):
            self.call("build 1 1", duration=0)
        plan = dict(status="plan", result="ok", level=1, revision=1, mask=1, theme=0,
                    job=0, seconds=0, duration=100, extensions=True, garden=True, offline=True, helper=False, owner_present=True)
        for invalid in (dict(theme=1), dict(mask=2), dict(level=3), dict(job=1), dict(helper=True),
                        dict(duration=604801), dict(offline=1), dict(seconds=True), dict(mask=3, level=2, job=1, seconds=1)):
            with self.assertRaises(ValueError):
                _decode(json.dumps(dict(plan, **invalid)))
        with self.assertRaises(ValueError):
            _decode(json.dumps(dict(status="decor", result="ok", revision=2, limit=10,
                                    items=[[1, 0, 0, 2]], area=1, elsewhere=[1])))
        self.serve(0, dict(status="inside", guest=True, revision=0, peers=[], area=2, theme=0,
                           plan_revision=2, owner_present=True, east=0, south=120))
        with self.assertRaises(ProtocolError):
            self.call("room 1")

    def test_visit_choices_and_guest_roster(self):
        roster = dict(status="guests", result="ok", limit=8, next=0,
                      rows=[dict(id=12, name="Ana", state="available")])
        offer = dict(status="invitation", name="Éléa", id=3, seconds=119, direct=True)
        inside = dict(status="inside", guest=True, revision=3, east=64, south=120,
                      peers=[dict(slot=0, east=0, south=120)])
        for index, action, reply in (
                (0, "guests", dict(roster, next=64)), (0, "page 64", roster),
                (0, "invite 12", dict(roster, result="sent")),
                (1, "inbox", offer), (1, "direct 3", dict(status="door_only")),
                (1, "gate 3", dict(status="too_far")), (1, "gate 3", inside),
                (0, "cancel 3", dict(roster, result="removed")),
                (1, "direct 3", dict(status="expired")), (1, "decline 4", dict(status="empty")),
                (1, "direct 5", inside), (1, "door", inside)):
            _, world, server = self.clients[index]
            self.serve(index, reply)
            self.assertEqual(self.call(action, index), reply)
            payload = struct.pack("!BBI", 1, 4, world.nonce) + ("housing." + action).encode()
            frame = struct.pack("!IH", 2 + len(payload), 512) + payload
            self.assertEqual(_read(server, len(frame), time.monotonic() + 2), frame)

    def test_visit_rights_and_malformed_replies(self):
        for action in ("guests 1", "invite", "direct 0", "gate -1", "direct 01", "inbox 8",
                       "decline 1 4", "cancel 9007199254740992", "invite 9\n", "invite +9"):
            with self.assertRaises(ValueError):
                self.call(action)
        with self.assertRaises(ValueError):
            self.call("direct 1", owner=55)
        self.serve(0, dict(status="inside", guest=False, revision=0, east=0, south=120, peers=[]))
        with self.assertRaises(ProtocolError):
            self.call("direct 1")
        for doc in (dict(status="invitation", name="A", id=True, seconds=3, direct=True),
                    dict(status="invitation", name="A", id=3, seconds=601, direct=True),
                    dict(status="invitation", name="A\n", id=3, seconds=9, direct=True),
                    dict(status="guests", result="ok", limit=8, next=0, rows=[dict(name="A", id=8, state="owner")]),
                    dict(status="inside", guest=True, east=0, south=120, revision=0,
                         peers=[dict(slot=0, east=0, south=96)] * 2)):
            with self.assertRaises(ValueError):
                _decode(json.dumps(doc))

    def test_reject_other_nonce_and_invalid_state(self):
        self.serve(0, {"status": "outside"}, self.clients[1][1].nonce)
        with self.assertRaises(ProtocolError):
            self.call("leave")
        for reply in (dict(status="inside", east=True, south=0), dict(status="inside", east=-257, south=0),
                      dict(status="inside", east=0, south=161), dict(status="door", x=0, y=float("nan"), z=0),
                      dict(status="door", x=2, z=1), dict(status="unowned", account=3), dict(status="redirect")):
            with self.assertRaises(ValueError):
                _decode(json.dumps(reply))
