import unittest
from unittest.mock import Mock, patch

from ..gateway import Link
from ..quest import REQUEST, REPLY
from . import duo, jev, uo


class Adventure(unittest.TestCase):
    def test_cooperation(self):
        config = duo.profile()
        result = duo.simulate(config)
        self.assertEqual(result, duo.simulate(config))
        self.assertEqual(result["status"], "passed")
        self.assertTrue(900 <= result["seconds"] <= 1200)
        actions = [e["action"] for e in result["events"]]
        for action in ("assist", "share", "regroup"):
            self.assertIn(action, actions)
        self.assertEqual(actions.count("complete"), 2)
        for hero in result["heroes"].values():
            self.assertEqual(hero["visited"], [p[0] for p in config["route"]])
            self.assertEqual(hero["reward"], 1)

    def test_timeout(self):
        result = duo.simulate(dict(duo.profile(), max_seconds=100))
        self.assertEqual(result["status"], "failed")
        self.assertFalse(any(h["reward"] for h in result["heroes"].values()))

    def test_fallback(self):
        for provider in (Mock(side_effect=TimeoutError), lambda i: {},
                         lambda i: {"choice": "clear", "confidence": 2, "type": "choice"}):
            self.assertEqual(jev.interpret(1, provider), ("unavailable", "uncertain"))
        answer = {"choice": "clear", "confidence": 0.6, "type": "choice"}
        self.assertEqual(jev.interpret(1, lambda i: answer), ("jev", "uncertain"))
        answer["confidence"] = 0.95
        events = duo.simulate(duo.profile(), lambda i: answer)["events"]
        self.assertEqual(sum(e["action"] == "collect" for e in events), 2)
        self.assertIn("assist", [e["action"] for e in events])

    def test_offline(self):
        with patch.object(jev, "ask") as api:
            duo.simulate(duo.profile())
            api.assert_not_called()


class Fixture:
    """Use the production dispatcher and binary quest codec against a fake world."""
    zone = None
    def __init__(self, uid, name):
        self.npcs, self.creatures = [], []
        self.runtime = 0
        self.nonce = self.generation = 1
        self.uid, self.name = uid, name
        self.position = (0, 0, 0)
        self.players = {3 - uid: (0, 0, 0)}
        self.link = Link(self)
        self.actions = []
        self.phase = 0
        self.blocked = self.reject = self.drift = False

    def call(self, route, **fields):
        return self.link.dispatch("/" + route, fields)

    def list_characters(self):
        return {self.uid: {"name": self.name}}

    def enter(self, uid):
        self.runtime = uid

    def move(self, dx, dz):
        x, _, z = self.position
        self.position = (x + dx, 0, z + dz)
        return 2 if self.blocked else 0

    def send(self, opcode, data):
        _, _, self.seq, self.action = REQUEST.unpack(data)
        self.actions.append(self.action)

    def receive(self, opcode, timeout):
        refused = self.reject and self.action
        if self.action and not refused:
            self.phase = self.action
        silver = 9 if self.drift and self.phase == 2 and not self.action else 1
        return REPLY.pack(1, 3 if refused else 0, self.phase, 1, self.seq,
                          6, 8 * self.phase, 1, 2, silver, 1, 2)


class Adapter(unittest.TestCase):
    def setUp(self):
        self.a, self.b = Fixture(1, "Aldric"), Fixture(2, "Lyra")
        self.pair = [uo.Pilot(f, f.name) for f in (self.a, self.b)]

    def play(self):
        return uo.welcome(self.pair, pause=lambda t: None)

    def test_pair(self):
        self.assertEqual(self.play()["status"], "passed")
        for world in (self.a, self.b):
            self.assertEqual(world.actions, [0, 1, 2, 0])
            self.assertGreater(world.link.input_id, 5)
            self.assertEqual(world.link.quest_id, 4)

    def test_refusal(self):
        self.a.reject = True
        with self.assertRaises(RuntimeError):
            self.play()
        self.assertEqual(self.a.actions, [0, 1])
        self.assertEqual(self.b.actions, [0])

    def test_missing_peer(self):
        self.b.players.clear()
        with patch.object(uo.time, "monotonic", side_effect=range(0, 1600, 100)):
            with self.assertRaises(TimeoutError):
                self.play()
        self.assertEqual(self.a.actions, [0])

    def test_blocked(self):
        self.b.blocked = True
        with self.assertRaises(RuntimeError):
            self.play()

    def test_jev_addon_config_parsing_and_offline_mode(self):
        raw = "1|1|openai-compatible|qwen2.5:7b|MY_OWN_API_KEY|127.0.0.1:11434|/v1/chat/completions|10|75|4"
        cfg = jev.parse_addon_config(raw)
        self.assertEqual(cfg["provider"], "openai-compatible")
        self.assertEqual(cfg["model"], "qwen2.5:7b")
        self.assertEqual(cfg["api_key_env"], "MY_OWN_API_KEY")
        self.assertEqual(cfg["endpoint_host"], "127.0.0.1:11434")
        self.assertAlmostEqual(cfg["confidence_threshold"], 0.75)
        self.assertEqual(cfg["max_bots"], 4)

        offline = jev.parse_addon_config("1|1|local-offline|none||127.0.0.1|/v1/systemone|5|85|2")
        self.assertEqual(jev.formation("ok", False, 0, True, config=offline),
                         {"source": "local", "signal": "close"})
        self.assertEqual(jev.interpret(0, provider=lambda _: (_ for _ in ()).throw(AssertionError("no net")),
                                       config=offline),
                         ("local", "help"))

        with self.assertRaises(ValueError):
            jev.parse_addon_config("1|1|jev-typesafe|jev-latest|sk-raw-secret|api.typesafe.ai|/v1/systemone|5|85|2")
        self.assertEqual(self.a.actions, [0])

    def test_mismatch(self):
        self.b.drift = True
        with self.assertRaisesRegex(RuntimeError, "snapshot"):
            self.play()

