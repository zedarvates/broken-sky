import unittest
from unittest.mock import Mock, call

from .combat import PRIMARY, REPLY, REQUEST, guard_result, interpose
from .gateway import Link
from .world import ProtocolError, WEST_FIELD


class GuardTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=7, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.intent = dict(sequence=1, skill="bs_interpose", target="9")

    def test_receipt_only_reports_prevented_hp_once(self):
        self.assertEqual(PRIMARY["warrior"][0], "sk_hew")
        self.world.receive.side_effect = [REPLY.pack(8, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(136, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(136, 7, 1, 9, 0, 3, 0, 0),
                                          REPLY.pack(136, 7, 1, 9, 1, 0, 0, 0)]
        self.assertEqual(self.link.dispatch("/attack", self.intent)["result"], "pending")
        for skill in ("bs_interpose", "sk_hew", "sk_mending_light"):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", dict(self.intent, skill=skill))
        self.assertEqual(self.link.dispatch("/cast-result", self.intent)["result"], "pending")
        self.assertEqual(self.link.dispatch("/cast-result", self.intent),
                         dict(sequence=1, target="9", result="ok", prevented=3))
        self.assertEqual(self.link.dispatch("/cast-result", self.intent)["result"], "stale")
        self.assertEqual(self.world.send.call_args_list,
                         [call(40, REQUEST.pack(op, 7, 1, 9)) for op in (8, 136, 136, 136)])

    def test_no_client_credit_or_damage_claim(self):
        for path in ("/attack", "/cast-result"):
            for key, value in (("actor", 2), ("prevented", 30), ("damage", 30), ("healed", 1),
                               ("hp", 99), ("party", True), ("shield", 1), ("reward", 5),
                               ("sequence", True), ("sequence", 0), ("target", "0"), ("target", "-2"),
                               ("target", 2), ("target", str(2**64))):
                with self.subTest(path=path, key=key), self.assertRaises(ValueError):
                    self.link.dispatch(path, {**self.intent, key: value})
        self.world.send.assert_not_called()

    def test_mismatched_forged_and_early_receipts(self):
        valid = [136, 7, 1, 9, 0, 2, 0, 0]
        for index, value in ((0, 135), (1, 2), (2, 2), (3, 4), (4, 7), (4, 8), (4, 9),
                             (5, 0), (5, 65536), (6, 99), (7, 1)):
            packet = valid.copy()
            packet[index] = value
            self.world.receive.return_value = REPLY.pack(*packet)
            with self.subTest(index=index, value=value), self.assertRaises(ProtocolError):
                guard_result(self.world, 1, "9")
        self.world.receive.return_value = REPLY.pack(*valid)[:-1]
        with self.assertRaises(ProtocolError):
            guard_result(self.world, 1, "9")
        self.world.receive.return_value = REPLY.pack(8, *valid[1:])
        with self.assertRaises(ProtocolError):
            interpose(self.world, 1, "9")

    def test_no_guard_outside_west_field(self):
        self.world.zone = "elsewhere"
        for path in ("/attack", "/cast-result"):
            with self.assertRaises(ValueError):
                self.link.dispatch(path, self.intent)
        self.world.send.assert_not_called()

    def test_refusals_carry_no_protection(self):
        for status, result in enumerate(("stale", "invalid_target", "unavailable",
                                         "out_of_range", "obstructed", "cooldown"), 1):
            self.world.receive.return_value = REPLY.pack(8, 7, 1, 9, status, 0, 0, 0)
            self.assertEqual(interpose(self.world, 1, "9"), dict(sequence=1, target="9", result=result))
