"""Each intent starts a new isolated Zig process."""
import os
import subprocess
import tempfile
import threading
import unittest

from accounts.service import AccountGateway as Gateway, PLAYER_PATHS
from odycer.gateway import Link
from odycer.world import WEST_FIELD


class Peer:
    zone = WEST_FIELD
    now = 100

    def __init__(self, who, folder):
        self.runtime = who
        self.nonce = 100 + who
        self.folder = folder

    def send(self, code, payload):
        assert code == 50 and len(payload) == 14 and payload[0] == 0xe6
        assert int.from_bytes(payload[1:5], "big") == self.nonce
        raw = subprocess.check_output(
            [os.environ["BS_WORKSHOP_PROBE"], str(self.runtime), str(self.now), payload.hex()],
            env=dict(os.environ, BS_PROFESSIONS_DIR=self.folder))
        self.ack = bytes.fromhex(raw.decode())

    def receive(self, code):
        assert code == 51
        return self.ack


@unittest.skipUnless(os.environ.get("BS_WORKSHOP_PROBE"), "requires workshop Zig probe")
class WorkshopTransport(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.gateway.links = {key*43: Link(Peer(i, tmp.name)) for i, key in enumerate("AB", 1)}
        self.sequence = 0

    def call(self, item, rev, player="A", **extra):
        self.sequence += 1
        return self.gateway.call("/uo/professions", dict(session=player*43, sequence=self.sequence,
                                 recipe=item, revision=rev, **extra), lambda key: self.assertEqual(key, player*43))

    def test_progress(self):
        self.assertIn("/uo/professions", PLAYER_PATHS)
        self.assertIn("/uo/professions", self.gateway.paths)
        self.assertEqual(self.call(4, 0)["result"], "missing")
        # The isolated ledger handles completed harvests. The live server owns
        # the timer and site reservation, which this process cannot simulate.
        with self.assertRaises(ValueError):
            self.call(1, 0)
        self.assertEqual(self.call(1, 0, phase="finish")["result"], "locked")
        for rev, item in enumerate([0, 4, 8, 12]):
            r = self.call(item, rev, phase="finish") if item in (0, 8) else self.call(item, rev)
            self.assertEqual((r["revision"], r["result"]), (rev+1, "ok"))
        self.assertEqual(r["rank"], [2]*4)
        self.assertEqual(r["stock"][::4], [1]*4)
        self.assertEqual(self.call(12, 3)["result"], "stale")
        self.assertEqual(self.call(0, 4, phase="finish")["result"], "cooling")
        self.assertEqual(self.call(255, 0, "B")["stock"], [0]*16)
        self.assertEqual(self.call(255, 0)["stock"], r["stock"])
        self.gateway.links["A"*43].world.now += 5
        self.assertEqual(self.call(1, 4, phase="finish")["stock"][1], 2)

    def test_untrusted_fields(self):
        with self.assertRaises(KeyError):
            self.call(0, 0, "X")
        for fields in (dict(character=2), dict(amount=99), dict(rank=75)):
            with self.assertRaises(ValueError):
                self.call(0, 0, phase="finish", **fields)
