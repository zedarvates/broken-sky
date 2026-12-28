import unittest
from unittest.mock import Mock, call, patch

from .catalog import read_catalog
from .combat import PRIMARY, REPLY, REQUEST, mend_result, mending_light
from .creatures import monster_templates
from .gateway import Link
from .world import ProtocolError, WEST_FIELD


class MendingTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=7, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.intent = dict(sequence=1, target="9", skill="sk_mending_light")

    def test_authored_secondary_skill(self):
        catalog = read_catalog()
        profile = monster_templates(catalog)["broken_sky_creatures.json"]["sk_mending_light"]
        self.assertEqual(profile, dict(heal=[30, 36], cast_ms=2000, range_cm=3000,
                                       min_level=1, cooldown_ms=1000))
        self.assertEqual(PRIMARY["healer"][0], "sk_dawn_spark")
        skill = next(s for s in catalog["classes"]["cl_mender"]["skills"] if s["id"] == self.intent["skill"])
        for key, value in (("slot", 1), ("target", "enemy"), ("cast_time_s", 0), ("range_cm", 3001),
                           ("power", {"heal": [0, 9]}), ("power", {"heal": [15, 11]}),
                           ("power", {"heal": [5, 65536]}), ("power", {"heal": [1, 5], "damage": [1, 2]})):
            with self.subTest(key=key, value=value), patch.dict(skill, {key: value}), self.assertRaises(ValueError):
                monster_templates(catalog)

    def test_effective_hp_only_and_no_second_cast(self):
        self.world.receive.side_effect = [REPLY.pack(7, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(135, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(135, 7, 1, 9, 0, 6, 100, 0),
                                          REPLY.pack(135, 7, 1, 9, 1, 0, 0, 0)]
        self.assertEqual(self.link.dispatch("/attack", self.intent)["result"], "pending")
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.assertEqual(self.link.dispatch("/cast-result", self.intent)["result"], "pending")
        self.assertEqual(self.link.dispatch("/cast-result", self.intent),
                         dict(sequence=1, target="9", result="ok", healed=6, hp=100))
        self.assertEqual(self.link.dispatch("/cast-result", self.intent)["result"], "stale")
        self.assertEqual(self.world.send.call_args_list,
                         [call(40, REQUEST.pack(op, 7, 1, 9)) for op in (7, 135, 135, 135)])

    def test_no_client_attestation_or_reward(self):
        for path in ("/attack", "/cast-result"):
            for key, value in (("healed", 6), ("hp", 1), ("damage", 1), ("reward", 5),
                               ("party", True), ("actor", 4), ("cast_ms", 0), ("monster", 3),
                               ("sequence", True), ("target", "0"), ("target", str(2**64))):
                with self.subTest(path=path, key=key), self.assertRaises(ValueError):
                    self.link.dispatch(path, {**self.intent, key: value})
        self.world.send.assert_not_called()

    def test_bad_receipts_cannot_confirm_healing(self):
        good = [135, 7, 1, 9, 0, 6, 100, 0]
        for index, value in ((0, 134), (1, 6), (2, 2), (3, 10), (4, 7), (4, 8), (4, 9),
                             (5, 0), (5, 65536), (6, 6), (6, 5), (7, 1)):
            packet = good.copy()
            packet[index] = value
            self.world.receive.return_value = REPLY.pack(*packet)
            with self.subTest(index=index, value=value), self.assertRaises(ProtocolError):
                mend_result(self.world, 1, "9")
        self.world.receive.return_value = REPLY.pack(*good)[:-1]
        with self.assertRaises(ProtocolError):
            mend_result(self.world, 1, "9")
        self.world.receive.return_value = REPLY.pack(7, *good[1:])
        with self.assertRaises(ProtocolError):
            mending_light(self.world, 1, "9")

    def test_refusals_do_not_expose_health(self):
        for status, result in enumerate(("stale", "invalid_target", "unavailable",
                                         "out_of_range", "obstructed", "cooldown"), 1):
            self.world.receive.return_value = REPLY.pack(7, 7, 1, 9, status, 0, 0, 0)
            self.assertEqual(mending_light(self.world, 1, "9"), dict(sequence=1, target="9", result=result))
