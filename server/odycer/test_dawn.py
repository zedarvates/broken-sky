"""Protocol and optional cross-language, four-client Dawn rehearsal."""
import os
import struct
import subprocess
import unittest
from unittest.mock import Mock

from . import dawn
from .gateway import Link
from .world import ProtocolError, WEST_FIELD, World


def player(i):
    world = World(Mock())
    world.runtime, world.nonce, world.zone = 101 + i, 1 + i, WEST_FIELD
    return world


class DawnTest(unittest.TestCase):
    def test_companion_requests(self):
        w = player(0)
        base = dict(action="recruit", sequence=1, copy="0")
        for npc in ("", "00", "-8", "0004", True, None, str(2**64)):
            with self.assertRaises(ValueError):
                dawn.request(w, dict(base, npc=npc))
        req = dawn.request(w, dict(base, npc="81"))
        self.assertEqual(dawn.REQUEST.unpack(req)[3:], (81, 9, 0))
        for op in ("roster", "dismiss"):
            packet = dawn.request(w, dict(base, action=op))
            for status, expected in ((7, "accompanied"), (8, "unaccompanied")):
                self.assertEqual(dawn.decode(w, packet, packet+bytes([status])+bytes(92)), {"status": expected})
            with self.assertRaises(ProtocolError):
                dawn.decode(w, packet, packet+bytes([7])+bytes(91)+b"x")
            with self.assertRaises(ValueError):
                dawn.request(w, dict(base, action=op, npc="81"))

    def test_strict_intents(self):
        world = player(0)
        for action, more in (("move", {"direction": True}), ("move", {"direction": -1}),
                             ("attack", {"target": "101"}), ("revive", {"hp": 1}),
                             ("use", {"paid": 1}), ("enter", {}), ("poll", {"copy": "0"}),
                             ("leave", {"copy": "18446744073709551616"})):
            with self.assertRaises(ValueError):
                dawn.command(world, dict({"action": action, "sequence": 1, "copy": "42"}, **more))

    def test_echo_owner_phase_and_reward(self):
        world = player(0)
        sent = dawn.request(world, dict(action="poll", sequence=1, copy="42"))
        frame = (sent + dawn.PREFIX.pack(1, 42) +
                 dawn.STATE.pack(4, 15, 70000, 1, 420, 60, 60, 1, 0, 0, 1, 0, 0, 0) +
                 b"".join(dawn.HERO.pack(101 + i, 0, 0, 100, 0, 0, 0) for i in range(4)))
        view = dawn.decode(world, sent, frame)
        self.assertEqual((view["phase"], view["lit"], len(view["actors"])), ("shield", 1, 7))
        for pos, bad in ((0, 0), (27, 44), (28, 255), (29, 0), (43, 3), (45, 1),
                         (55, 102), (60, 101), (61, 7)):
            with self.assertRaises(ProtocolError, msg=str(pos)):
                dawn.decode(world, sent, frame[:pos] + bytes([bad]) + frame[pos+1:])
        for short in (frame[:-1], frame+b"0"):
            with self.assertRaises(ProtocolError):
                dawn.decode(world, sent, short)

    def test_deferred_chest_after_exit(self):
        world = player(0)
        for action, token, code, result in (("leave", "42", 5, "pending"), ("recover", "0", 6, "recovered")):
            sent = dawn.request(world, dict(action=action, sequence=2, copy=token))
            self.assertEqual(dawn.decode(world, sent, sent+bytes([code])+bytes(92)), {"status": result})
            with self.assertRaises(ProtocolError):
                dawn.decode(world, sent, sent+bytes([11-code])+bytes(92))
        with self.assertRaises(ValueError):
            dawn.request(world, dict(action="recover", sequence=3, copy="42"))

    def test_four_links(self):
        if not os.getenv("DAWN_PROBE"):
            self.skipTest("Set DAWN_PROBE to the offline Zig transport fixture")
        with subprocess.Popen([os.environ["DAWN_PROBE"]], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
            try:
                self.rehearse(proc)
            finally:
                proc.stdin.close()
                proc.wait(timeout=5)
            self.assertEqual(proc.returncode, 0)

    def rehearse(self, proc):
        def send(op, data):
            self.assertEqual(op, 40)
            proc.stdin.write(struct.pack("!I", now) + data)
            proc.stdin.flush()

        def receive(op):
            self.assertEqual(op, 44)
            return proc.stdout.read(112)

        clients = []
        for i in range(4):
            w = player(i)
            w.send, w.receive = send, receive
            clients.append(Link(w))

        def act(i, action="poll", **args):
            link = clients[i]
            return link.dispatch("/crypt", dict(sequence=link.crypt_id+1, action=action,
                                               copy="0" if action=="enter" else "42", **args))

        now = 100
        for i in range(4):
            self.assertEqual(act(i, "enter")["phase"], "waiting" if i < 3 else "watch")
        with self.assertRaises(ValueError):
            clients[0].dispatch("/crypt", dict(sequence=1, action="leave", copy="42"))
        for target in ("watch1", "watch2"):
            now += 1000
            for i in range(4):
                act(i, "attack", target=target)
        self.assertEqual(act(0)["phase"], "gate")
        act(2, "use")
        for _ in range(3):
            now += 1000
            for i in range(4):
                act(i, "attack", target="keeper")
        self.assertEqual(act(0)["phase"], "shield")
        now += 1000
        self.assertEqual(act(0, "attack", target="keeper")["actors"][-1]["hp"], 420)
        # Simulate lost connection then return on the same party slot.
        self.assertEqual(act(3, "leave")["status"], "outside")
        self.assertEqual(act(3, "enter")["remaining"], 894000)
        # Leave the adds up. At hit 13 player 0 falls, and hit 14
        # interrupts player 1. Player 3 must move closer to complete it.
        now = 47600
        self.assertEqual(act(0)["actors"][0]["hp"], 0)
        for _ in range(8):
            act(1, "revive")
            now += 500
        self.assertEqual(act(0)["actors"][0]["hp"], 0)
        for _ in range(2):
            act(3, "move", direction=2)
            now += 200
        for _ in range(9):
            act(3, "revive")
            now += 500
        hero = act(0)["actors"][0]
        self.assertEqual((hero["hp"], hero["protection"]), (30, 25))
        self.assertEqual(act(0, "attack", target="watch1")["actors"][0]["protection"], 0)
        now = 110100
        restart = act(3)
        self.assertEqual((restart["phase"], restart["wipes"], restart["remaining"]), ("gate", 1, 790000))
        self.assertEqual(act(0, "use")["phase"], "keeper")
        for _ in range(3):
            now += 1000
            for i in range(4):
                act(i, "attack", target="keeper")
        self.assertEqual(act(0)["phase"], "shield")
        for _ in range(2):
            now += 200
            act(0, "move", direction=2)
            act(1, "move", direction=3)
        for _ in range(48):
            now += 500
            act(0, "use")
            if act(1, "use")["phase"] == "keeper":
                break
        self.assertEqual(act(2)["phase"], "keeper")
        for _ in range(7):
            now += 1000
            for i in range(4):
                act(i, "attack", target="keeper")
        for i in range(4):
            self.assertEqual(act(i)["remaining"], 300000)
        for i in range(4):
            act(i, "use")  # drop this reply, then retry with a fresh sequence
            view = act(i, "use")
            self.assertEqual((view["status"], view["paid"], view["gold"], view["xp"]),
                             ("cleared", 1, 5, 20))
            for _ in range(32):
                me = next(r for r in act(i)["actors"] if r["actor"] == str(101+i))
                dx, dz = -1.45-me["x"], 1.60-me["z"]
                if dx*dx + dz*dz <= .64:
                    break
                now += 200
                act(i, "move", direction=(0 if dx > 0 else 1) if abs(dx) > abs(dz) else (3 if dz > 0 else 2))
            self.assertEqual(act(i, "leave")["status"], "outside")
            self.assertEqual(act(i, "leave")["status"], "outside")
