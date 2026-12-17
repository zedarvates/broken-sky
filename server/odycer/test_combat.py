import json
from pathlib import Path
import unittest
from unittest.mock import Mock, patch

from .catalog import read_catalog
from .combat import REPLY, REQUEST, hew
from .creatures import dawn_spark, knight_hew, monster_templates, progression, quick_shot
from .gateway import Link
from .world import ProtocolError, WEST_FIELD


class CombatTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=7, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.intent = dict(sequence=1, skill="sk_hew", target="9")

    def test_authored_skill(self):
        source = read_catalog()
        self.assertEqual(knight_hew(source), dict(damage=[9, 12], range_cm=250,
                                                   cooldown_ms=1000, min_level=1))
        source["classes"]["cl_knight"]["skills"][0]["power"]["damage"] = [12, 9]
        with self.assertRaises(ValueError):
            knight_hew(source)

    def test_level_profile(self):
        curve = monster_templates(read_catalog())["broken_sky_creatures.json"]["progression"]
        self.assertEqual(curve["max_level"], 25)
        self.assertEqual(curve["xp_to_next"][:2], [100, 150])
        self.assertEqual(sum(curve["xp_to_next"]), 38250)
        self.assertEqual((curve["health_at_level_1"], curve["health_per_level"]), (100, 20))
        self.assertEqual((curve["above_per_level"], curve["above_most_levels"],
                          curve["below_zero_at"], curve["power_per_level"]), (0.1, 5, 5.5, 0.08))

    def test_invalid_level_profile(self):
        source = json.loads((Path(__file__).resolve().parents[2] /
                             "game/Content/BrokenSky/Data/classes.json").read_text(encoding="utf-8-sig"))
        levels = source["levels"]
        for field, value in (("xp_to_next", [1]), ("xp_to_next", [True] * 24),
                             ("xp_to_next", [0] * 24), ("health_per_level", -1),
                             ("power_per_level", float("nan")), ("max_level", 26)):
            with self.subTest(field=field), patch.dict(levels, {field: value}):
                with patch.object(Path, "read_text", return_value=json.dumps(source)), self.assertRaises(ValueError):
                    progression()
        with patch.dict(levels["kill_xp"], below_zero_at=0):
            with patch.object(Path, "read_text", return_value=json.dumps(source)), self.assertRaises(ValueError):
                progression()

    def test_rune_profile(self):
        catalog = read_catalog()
        self.assertEqual(monster_templates(catalog)["broken_sky_creatures.json"]["sk_rune_bolt"],
                         dict(damage=[16, 20], cast_ms=1500, speed_cm_s=3500, range_cm=3000,
                              cooldown_ms=1000, min_level=1))
        skill = catalog["classes"]["cl_mage"]["skills"][0]
        for field, value in (("cast_time_s", 0), ("projectile_speed_cm_s", 0), ("range_cm", 3001)):
            with patch.dict(skill, {field: value}), self.assertRaises(ValueError):
                monster_templates(catalog)

    def test_rune_cast_and_receipt(self):
        intent = dict(self.intent, skill="sk_rune_bolt")
        receipt = dict(sequence=1, target="9")
        for extra in (dict(cast_ms=0), dict(damage=99), dict(result="ok"), dict(action=134)):
            for route, request in (("/attack", intent), ("/cast-result", receipt)):
                with self.assertRaises(ValueError):
                    self.link.dispatch(route, {**request, **extra})
        self.world.send.assert_not_called()
        self.world.receive.side_effect = [REPLY.pack(6, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(134, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(6, 7, 2, 9, 6, 0, 0, 0),
                                          REPLY.pack(134, 7, 1, 9, 0, 17, 33, 0),
                                          REPLY.pack(134, 7, 1, 9, 1, 0, 0, 0)]
        self.assertEqual(self.link.dispatch("/attack", intent), dict(receipt, result="pending"))
        self.assertEqual(self.link.dispatch("/cast-result", receipt), dict(receipt, result="pending"))
        self.assertEqual(self.link.dispatch("/attack", dict(intent, sequence=2))["result"], "cooldown")
        self.assertEqual(self.link.dispatch("/cast-result", receipt),
                         dict(receipt, result="ok", damage=17, hp=33, xp="0"))
        self.assertEqual(self.link.dispatch("/cast-result", receipt), dict(receipt, result="stale"))

    def test_rune_rejects_immediate_damage(self):
        for status in (0, 7, 8):
            self.world.receive.return_value = REPLY.pack(6, 7, 1, 9, status, 16, 34, 0)
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/attack", dict(self.intent, skill="sk_rune_bolt"))

    def test_twin_profile(self):
        catalog = read_catalog()
        self.assertEqual(monster_templates(catalog)["broken_sky_creatures.json"]["sk_twin_cut"],
                         dict(damage=[5, 7], hits=2, gap_ms=180, range_cm=220, cooldown_ms=1000, min_level=1))
        power = catalog["classes"]["cl_skirmisher"]["skills"][0]["power"]
        for invalid in (1, 3, True, 2.0):
            power["hits"] = invalid
            with self.assertRaises(ValueError):
                monster_templates(catalog)

    @patch("server.odycer.combat.time.sleep")
    def test_second_cut_receipt(self, sleep):
        intent = dict(self.intent, skill="sk_twin_cut")
        for extra in (dict(hits=3), dict(gap_ms=1), dict(action=133)):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", {**intent, **extra})
        self.world.receive.side_effect = [REPLY.pack(5, 7, 1, 9, 0, 6, 4, 0),
                                          REPLY.pack(133, 7, 1, 9, 8, 0, 0, 0),
                                          REPLY.pack(133, 7, 1, 9, 7, 4, 0, 15)]
        result = self.link.dispatch("/attack", intent)
        self.assertEqual(result, dict(sequence=1, target="9", damage=10, hits=[6, 4],
                                      hp=0, xp="15", result="defeated"))
        self.assertEqual([REQUEST.unpack(c.args[1])[0] for c in self.world.send.call_args_list], [5, 133, 133])
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", intent)

    def test_lethal_first_cut_skips_second(self):
        self.world.receive.return_value = REPLY.pack(5, 7, 1, 9, 7, 2, 0, 15)
        result = self.link.dispatch("/attack", dict(self.intent, skill="sk_twin_cut"))
        self.assertEqual(result["hits"], [2])
        self.world.send.assert_called_once_with(40, REQUEST.pack(5, 7, 1, 9))

    @patch("server.odycer.combat.time.sleep")
    def test_interrupted_second_cut(self, sleep):
        self.world.receive.side_effect = [REPLY.pack(5, 7, 1, 9, 0, 5, 45, 0),
                                          REPLY.pack(133, 7, 1, 9, 4, 0, 0, 0)]
        result = self.link.dispatch("/attack", dict(self.intent, skill="sk_twin_cut"))
        self.assertEqual(result["interrupted"], "out_of_range")
        self.assertEqual(result["hits"], [5])
        self.assertEqual(result["damage"], 5)

    def test_dawn_spark_template(self):
        catalog = read_catalog()
        index = monster_templates(catalog)["broken_sky_creatures.json"]
        self.assertEqual(index["sk_dawn_spark"], dict(damage=[8, 10], range_cm=2500,
                                                     cooldown_ms=1000, min_level=1))
        skill = catalog["classes"]["cl_mender"]["skills"][0]
        for field, value in (("range_cm", 2501), ("damage_kind", "piercing"), ("cast_time_s", 1),
                             ("target", "ally"), ("power", {"damage": [8, 10], "heal": [8, 10]})):
            old = skill[field]
            skill[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                dawn_spark(catalog)
            skill[field] = old

    def test_dawn_spark_sequence_and_echo(self):
        intent = dict(self.intent, skill="sk_dawn_spark")
        for extra in (dict(heal=10), dict(damage_kind="holy"), dict(range_cm=10000)):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", {**intent, **extra})
        self.world.receive.return_value = REPLY.pack(4, 7, 1, 9, 0, 10, 40, 0)
        self.assertEqual(self.link.dispatch("/attack", intent)["hp"], 40)
        self.world.send.assert_called_once_with(40, REQUEST.pack(4, 7, 1, 9))
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", dict(self.intent, skill="sk_quick_shot"))
        self.world.receive.return_value = REPLY.pack(3, 7, 2, 9, 0, 10, 30, 0)
        with self.assertRaises(ProtocolError):
            self.link.dispatch("/attack", dict(intent, sequence=2))

    def test_quick_shot_profile(self):
        source = read_catalog()
        self.assertEqual(quick_shot(source), dict(damage=[8, 11], range_cm=3000,
                                                 cooldown_ms=1000, min_level=1))
        skill = source["classes"]["cl_archer"]["skills"][0]
        for field, value in (("range_cm", 3001), ("damage_kind", "light"),
                             ("cast_time_s", True), ("slot", 2), ("power", {"damage": [0, 9]})):
            old = skill[field]
            skill[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                quick_shot(source)
            skill[field] = old

    def test_archer_shares_attack_sequence(self):
        request = dict(self.intent, skill="sk_quick_shot")
        for extra in (dict(damage=10), dict(range_cm=10000), dict(skill=[]), dict(piercing=True)):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", {**request, **extra})
        self.world.receive.return_value = REPLY.pack(3, 7, 1, 9, 0, 9, 41, 0)
        self.assertEqual(self.link.dispatch("/attack", request),
                         dict(sequence=1, target="9", result="ok", damage=9, hp=41, xp="0"))
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.world.send.assert_called_once_with(40, REQUEST.pack(3, 7, 1, 9))

    def test_archer_rejects_hew_echo(self):
        self.world.receive.return_value = REPLY.pack(1, 7, 1, 9, 0, 9, 41, 0)
        with self.assertRaises(ProtocolError):
            self.link.dispatch("/attack", dict(self.intent, skill="sk_quick_shot"))

    def test_intent_only(self):
        for extra in (dict(skill="other"), dict(hp=0), dict(damage=8), dict(xp=15),
                      dict(position=[0, 0, 0]), dict(sequence=True), dict(sequence=2**31),
                      *(dict(target=v) for v in (9, False, "09", "0", str(2**64)))):
            with self.assertRaises(ValueError):
                self.link.dispatch("/attack", {**self.intent, **extra})
        self.world.zone = None
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.world.send.assert_not_called()

    def test_refusal_consumes_sequence(self):
        self.world.receive.return_value = REPLY.pack(1, 7, 1, 9, 6, 0, 0, 0)
        self.assertEqual(self.link.dispatch("/attack", self.intent),
                         dict(sequence=1, target="9", result="cooldown"))
        with self.assertRaises(ValueError):
            self.link.dispatch("/attack", self.intent)
        self.world.send.assert_called_once_with(40, REQUEST.pack(1, 7, 1, 9))

    def test_confirmed_kill(self):
        self.world.receive.return_value = REPLY.pack(1, 7, 1, 9, 7, 3, 0, 15)
        self.assertEqual(self.link.dispatch("/attack", self.intent),
                         dict(sequence=1, target="9", result="defeated", damage=3, hp=0, xp="15"))

    def test_pickup_intent_and_replay(self):
        intent = dict(sequence=1, target="9")
        for field in ("item", "quantity", "gold", "death", "position", "owner", "skill"):
            with self.assertRaises(ValueError):
                self.link.dispatch("/loot", dict(intent, **{field: 1}))
        request = REQUEST.pack(2, 7, 1, 9)
        self.world.receive.return_value = request + bytes([8])
        self.assertEqual(self.link.dispatch("/loot", intent), dict(intent, result="not_owner"))
        with self.assertRaises(ValueError):
            self.link.dispatch("/loot", intent)
        self.world.send.assert_called_once_with(40, request)

    def test_pickup_rejects_mismatched_results(self):
        request = REQUEST.pack(2, 7, 1, 9)
        for packet in (request, request + bytes([9]), request + bytes(2),
                       REQUEST.pack(1, 7, 1, 9) + bytes(1), REQUEST.pack(2, 7, 1, 8) + bytes(1)):
            self.world.receive.return_value = packet
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/loot", dict(sequence=1, target="9"))

    def test_invalid_reply(self):
        good = REPLY.pack(1, 7, 1, 9, 0, 10, 40, 0)
        for packet in (good[:-1], good+b"x", REPLY.pack(1, 7, 1, 8, 0, 10, 40, 0),
                       REPLY.pack(1, 6, 1, 9, 0, 10, 40, 0), REPLY.pack(1, 7, 2, 9, 0, 10, 40, 0),
                       REPLY.pack(1, 7, 1, 9, 7, 10, 40, 0), REPLY.pack(1, 7, 1, 9, 0, 10, 0, 0),
                       REPLY.pack(1, 7, 1, 9, 3, 0, 0, 15), REPLY.pack(1, 7, 1, 9, 8, 0, 0, 0)):
            self.world.receive.return_value = packet
            with self.assertRaises(ProtocolError):
                hew(self.world, 1, "9")
