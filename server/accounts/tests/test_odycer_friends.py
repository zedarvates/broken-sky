"""Authenticated session routing and binary friend frames over isolated socket pairs."""
import json
import socket
import struct
import threading
import time
import unittest

from accounts.odycer_market import Gateway, validate_evening
from odycer.bridge import _read
from odycer.friends import _decode
from odycer.gateway import Link
from odycer.world import ProtocolError, WEST_FIELD, World


def frame(opcode, payload):
    return struct.pack("!IH", len(payload) + 2, opcode) + payload


class FriendTransport(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.gateway.links = {}
        self.clients = []
        for i in (1, 2):
            stream, server = socket.socketpair()
            self.addCleanup(stream.close)
            self.addCleanup(server.close)
            world = World(stream)
            world.runtime, world.nonce, world.zone = 100 + i, 200 + i, WEST_FIELD
            key = str(i) * 43
            self.gateway.links[key] = Link(world)
            self.clients.append((key, world, server))

    def invoke(self, i, **args):
        return self.gateway.call("/uo/friends", dict(session=self.clients[i][0], ask=3, **args), lambda _: None)

    def serve(self, i, rows, result="ok", nonce=None):
        _, world, server = self.clients[i]
        header = struct.pack("!BBI", 1, 0, world.nonce if nonce is None else nonce)
        server.sendall(frame(512, header + json.dumps(dict(rows=rows, result=result, remaining=0)).encode()))

    def check_request(self, i, message):
        _, world, server = self.clients[i]
        expected = frame(512, struct.pack("!BBI", 1, 4, world.nonce) + message)
        self.assertEqual(_read(server, len(expected), time.monotonic() + 2), expected)

    def test_account_gateway_keeps_distinct_sessions_and_64bit_tickets(self):
        self.assertIn("/uo/friends", self.gateway.paths)
        for i, action in enumerate(("add", "visit")):
            ticket = 2**64 - 1 - i
            row = dict(name="Aëlys", state="nearby" if not i else "friend", zone="West Field", ticket=ticket)
            self.serve(i, [row])
            data = self.invoke(i, action="poll")
            self.check_request(i, b"poll")
            self.assertEqual(data["rows"][0], dict(row, ticket=str(ticket)))
            self.serve(i, [], "sent")
            self.invoke(i, action=action, ticket=str(ticket))
            self.check_request(i, f"{action} {ticket}".encode())

    def test_explicit_decision_does_not_consume_party_invitation(self):
        for i, action in enumerate(("accept", "decline")):
            _, world, server = self.clients[i]
            server.sendall(frame(301, struct.pack("!QI", 900, 12)))
            self.serve(i, [], "waiting")
            self.assertEqual(self.invoke(i, action="peek")["result"], "waiting")
            self.check_request(i, b"peek")
            self.serve(i, [], "accepted" if not i else "declined")
            self.invoke(i, action=action, ticket="77")
            self.check_request(i, f"{action} 77".encode())
            self.assertEqual(world.inviter, "900")
            self.assertEqual(self.gateway.links[self.clients[i][0]].party_id, 0)

    def test_rejects_claims_and_malformed_requests_before_sending(self):
        for field in ("account", "target", "actor", "hero", "zone", "position", "combat",
                      "nonce", "price", "remaining", "deadline", "minutes", "role"):
            with self.assertRaises(ValueError):
                self.invoke(0, action="visit", ticket="5", **{field: 1})
        for ticket in (None, 1, True, "", "0", "01", "5\n", "5 1", str(2**64)):
            with self.assertRaises(ValueError):
                self.invoke(0, action="accept", ticket=ticket)
        for action in ("poll", "peek", "teleport", "decline 5", "party", 2, None):
            with self.assertRaises(ValueError):
                self.invoke(0, action=action, ticket="5")
        server = self.clients[0][2]
        server.setblocking(False)
        with self.assertRaises(BlockingIOError):
            server.recv(1)

    def test_selection_realm_and_retired_session(self):
        key, world, _ = self.clients[0]
        for attr, bad in (("zone", None), ("zone", "0" * 64), ("runtime", 0), ("nonce", 0)):
            saved = getattr(world, attr)
            setattr(world, attr, bad)
            with self.assertRaises(ValueError):
                self.invoke(0, action="poll")
            setattr(world, attr, saved)
        self.gateway.links[key].evening = self.gateway.links[key].retired = True
        with self.assertRaises(KeyError):
            self.invoke(0, action="poll")
        with self.assertRaises(KeyError):
            self.gateway.call("/uo/friends", dict(session="0" * 43, action="poll"), lambda _: None)

    def test_wrong_nonce_retires_only_faulty_link(self):
        self.serve(0, [], nonce=self.clients[1][1].nonce)
        with self.assertRaises(ProtocolError):
            self.invoke(0, action="poll")
        self.assertNotIn(self.clients[0][0], self.gateway.links)
        self.assertIn(self.clients[1][0], self.gateway.links)

    def test_disconnect_and_denial_do_not_change_movement_or_retry(self):
        _, world, _ = self.clients[0]
        world.position = [10, 0, 20]
        for result in ("refused", "expired", "combat", "blocked", "cooldown"):
            self.serve(0, [dict(name="Nora", state="offline", zone="", ticket=0)], result)
            doc = self.invoke(0, action="poll")
            self.assertEqual(doc["result"], result)
            self.assertEqual(doc["rows"][0]["ticket"], "0")
            self.assertEqual(world.position, [10, 0, 20])
            self.assertEqual(world.sequence, 0)
            self.check_request(0, b"poll")

    def test_strict_rows_no_internal_fields(self):
        row = dict(name="Nora", state="incoming_visit", ticket=999, zone="West Field")
        for patch in (dict(ticket=False), dict(name=""), dict(zone="Crypt"), dict(state="offline"),
                      dict(account=8), dict(state="forged"), dict(ticket=2**64)):
            with self.assertRaises(ValueError):
                _decode(json.dumps(dict(result="ok", rows=[dict(row, **patch)], remaining=1)))

    def test_f1_minutes_use_existing_catalogue(self):
        doc = dict(evening=1, revision=2, key="friend_visit_min", value=30,
                   scope=dict(context="outdoor", boss=0, difficulty=0))
        validate_evening(doc, len(json.dumps(doc)))
        with self.assertRaises(ValueError):
            validate_evening(dict(doc, value=True), len(json.dumps(doc)))
