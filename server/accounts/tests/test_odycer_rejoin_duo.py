"""Concurrent West Field logout and reauthentication over isolated socket pairs."""
from concurrent.futures import ThreadPoolExecutor
from contextlib import nullcontext
import json
import socket
import struct
import threading
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from accounts.odycer_market import Gateway
from odycer.bridge import _read
from odycer.gateway import Link
from odycer.world import WEST_FIELD, World


def frame(opcode, payload):
    return struct.pack("!IH", 2 + len(payload), opcode) + payload


class Departure(threading.Event):
    """Signal entry into the real wait without relying on scheduler timing."""

    def __init__(self):
        super().__init__()
        self.waiting = threading.Event()

    def wait(self, timeout=None):
        self.waiting.set()
        return super().wait(timeout)


class DuoRejoin(unittest.TestCase):
    def pair(self):
        client, peer = socket.socketpair()
        self.addCleanup(client.close)
        self.addCleanup(peer.close)
        return client, peer

    def test_reverse_departures_release_only_the_matching_login(self):
        gateway = Gateway.__new__(Gateway)
        gateway.lock = threading.Lock()
        gateway.stop = threading.Event()
        gateway.links = {}
        gateway.manifest = bytes(32)
        gateway.provider = SimpleNamespace(host="login", port=1, game_host="game", game_port=2)
        gateway.departure_timeout = 4
        accounts = (17, 83)
        names = {b"One": 17, b"Two": 83}
        old, links, peers, streams = {}, {}, {}, {}
        thread = threading.local()

        def request(key, path):
            return gateway.call("/uo/" + path, {"ask": 1, "session": key}, lambda _: None)

        for account in accounts:
            sock, peers[account] = self.pair()
            world = World(sock)
            world.account_id = account
            world.nonce = world.runtime = 100 + account
            world.zone = WEST_FIELD
            link = links[account] = Link(world)
            link.departed = Departure()
            old[account] = str(account).zfill(43)
            gateway.links[old[account]] = link
            for closing in (False, True):
                data = dict(close=closing, combat=False, kick=False, afk=False, target=0)
                payload = struct.pack("!BBI", 1, 0, world.nonce) + json.dumps(data).encode()
                peers[account].sendall(frame(512, payload))
            self.assertEqual(request(old[account], "logout"), {})
            with self.assertRaises(KeyError):
                request(old[account], "heroes")
            streams[account], game = self.pair()
            prefix = struct.pack("!BQ", 1, account)
            game.sendall(frame(2, prefix + bytes(2)) + frame(95, bytes(64)) + frame(14, prefix + bytes(40)))

        def identify(stream, user, password):
            thread.account = names[user]
            return thread.account, b"fixture"

        def connect(provider, host, port):
            if port == provider.port:
                return nullcontext()
            self.assertTrue(links[thread.account].closed_by_peer)
            return streams[thread.account]

        def finish(account):
            peer = peers[account]
            peer.shutdown(socket.SHUT_WR)
            link = links[account]
            with link.lock:
                gateway._maintain(old[account], link)
            header = struct.pack("!BBI", 1, 3, 100 + account)
            expected = frame(512, header + b"leave") + frame(512, header + b"lost") + frame(3, b"")
            self.assertEqual(_read(peer, len(expected), time.monotonic() + 1), expected)
            self.assertNotIn(old[account], gateway.links)

        with patch("odycer.world._connect", connect), patch("odycer.world._login", identify):
            with ThreadPoolExecutor(max_workers=2) as pool:
                calls = {a: pool.submit(gateway.login, name.decode(), "fixture") for name, a in names.items()}
                for link in links.values():
                    self.assertTrue(link.departed.waiting.wait(2))
                self.assertFalse(any(f.done() for f in calls.values()))
                for account in reversed(accounts):
                    finish(account)
                    key = calls[account].result(timeout=2)["session"]
                    self.assertNotIn(key, old.values())
                    self.assertEqual(gateway.links[key].world.account_id, account)
                    if account == accounts[1]:
                        self.assertFalse(calls[accounts[0]].done())
        self.assertEqual(len(gateway.links), 2)
        for key in old.values():
            with self.assertRaises(KeyError):
                request(key, "heroes")
