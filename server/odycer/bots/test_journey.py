import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch, Mock

from . import jev, journey


class TeamTests(unittest.TestCase):
    def test_spacing(self):
        self.assertEqual(journey.spacing("scout", False, 0, 3), 3)
        self.assertEqual(journey.spacing("scout", False, 2, 3), 1)
        self.assertEqual(journey.spacing("close", False, 0, 3), 1)
        self.assertEqual(journey.spacing("scout", True, 0, 3), 0)
        self.assertEqual(journey.spacing("cover", False, 0, 3), 0)

    def test_private_context(self):
        with patch.object(jev, "query", return_value={"choice":"scout","confidence":.97,"type":"choice"}) as api:
            self.assertEqual(jev.formation("Go ahead", False, 0, True)["signal"], "scout")
            self.assertEqual(set(json.loads(api.call_args.args[0])),
                             {"report","ally_wounded","nearby_threats","together"})

    def test_abstain(self):
        for ans in ({"choice":"scout","confidence":.52,"type":"choice"}, {},
                    {"choice":"attack","confidence":1,"type":"choice"}):
            with patch.object(jev, "query", return_value=ans):
                self.assertEqual(jev.formation("?",True,1,True)["signal"], "close")
        with patch.object(jev, "query", side_effect=TimeoutError):
            self.assertEqual(jev.formation("?",False,0,False)["source"], "unavailable")

    def test_memories_persist_separately(self):
        spec = json.loads(Path(journey.__file__).with_name("party.json").read_text(encoding="utf-8-sig"))
        with tempfile.TemporaryDirectory() as tmp:
            def load(name):
                return journey.Member(name, spec[name], Path(tmp))
            a,b = load("Aldric"),load("Lyra")
            a.memory["wounds"] = 2
            a.remember("Hill")
            b.remember("Bridge")
            self.assertEqual(load("Aldric").memory["wounds"], 2)
            self.assertEqual(load("Lyra").memory["places"], ["Bridge"])
            self.assertNotEqual(a.memory["temperament"],b.memory["temperament"])
            a.path.write_bytes(b.path.read_bytes())
            with self.assertRaises(ValueError):
                load("Aldric")

    def test_movement_guard(self):
        self.assertEqual(journey.cell((-1.26,0,1.25)),(-3,3))
        with tempfile.TemporaryDirectory() as tmp:
            m=journey.Member("Lyra", {"temperament":"protector"},Path(tmp))
            m.view={"position":[0,0,0]}
            m.send=Mock()
            with self.assertRaises(RuntimeError):
                m.move((1,0,0))
            m.send.assert_not_called()

    def test_sword_detour(self):
        grid = {"width": 9, "height": 2, "low": [0,0],
                "edges": [0]+[1]*8+[0]*9}
        path = journey.approach(grid,(0,0,0),(4,0,0))
        self.assertEqual(path[0], (0,0,0))
        self.assertLessEqual(journey.distance(path[-1], (4,0,0)), 1.55)
        self.assertEqual(path[-2::-1][-1], path[0])
        grid["edges"][1] = 0
        with self.assertRaises(ValueError):
            journey.approach(grid,(0,0,0),(4,0,0))

    def test_replay_has_no_game_commands(self):
        from .replay import Playback
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp)
            frames = []
            for t in range(20):
                team = {}
                for name,uid,peer in [("Aldric","1","2"),("Lyra","2","1")]:
                    team[name] = dict(actor=uid, position=[t,0,0], peers=[{"actor":peer}])
                frames.append(json.dumps(dict(t=t,actors=team)))
            (src/"frames.jsonl").write_text("\n".join(frames))
            (src/"events.jsonl").write_text(json.dumps(dict(action="cover",target="7",t=8)))
            playback = Playback(src,"Lyra")
            with self.assertRaises(ValueError):
                playback.dispatch("/uo/attack",dict(session=playback.key))
            with self.assertRaises(ValueError):
                playback.dispatch("/uo/input",dict(session="bad",sequence=1))
            self.assertEqual(playback.shots[1]["position"],[8,0,0])

class SupportTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.specs = json.loads(Path(journey.__file__).with_name("party.json").read_text(encoding="utf-8-sig"))
        self.team = self.load()
        self.events = []
        self.before = [dict(level=1, xp="0", hp=65), dict(level=1, xp="0", hp=78)]
        for m, old, xp in zip(self.team, self.before, ["8", "7"]):
            m.view = dict(vitals=dict(old, xp=xp))

    def load(self):
        return [journey.Member(n, self.specs[n], self.folder) for n in ("Aldric", "Lyra")]

    def log(self, action, **data):
        self.events.append((action, data))

    def test_reverse_care_and_return(self):
        mage, knight = self.team
        mage.view["vitals"]["hp"] += 20
        knight.memory["wounds"] = 1
        journey.aftermath(self.team, self.before, "42", self.log)
        self.assertEqual(mage.memory["last_care"]["by"], "Lyra")
        self.assertEqual(knight.memory["tended"], 1)
        self.assertEqual([m.memory["shared_xp"] for m in self.team], [8, 7])
        for member in self.team:
            member.remember("Maera")
        a,b = self.load()
        self.assertIn("bouclier", b.memory["dialogue"][0]["text"])
        self.assertNotIn("tended", a.memory)
        self.assertEqual(a.memory["last_care"]["net_hp"], 20)

    def test_past_and_no_repetition(self):
        mage, knight = self.team
        journey.recall(mage, knight, self.log)
        self.assertEqual(self.events, [])
        knight.memory.update(wounds=2, places=["Maera"])
        mage.memory["tended"] = 2
        for _ in range(2):
            journey.recall(mage, knight, self.log)
        self.assertEqual([e["hero"] for _,e in self.events], ["Lyra","Aldric"])
        self.assertIn("soignée", self.events[-1][1]["text"])

    def test_no_invented_care(self):
        self.team[1].view["vitals"].update(level=2, hp=98)
        journey.aftermath(self.team, self.before, "42", self.log)
        self.team[1].view["vitals"].update(level=1, xp="0")
        journey.aftermath(self.team, self.before, "42", self.log)
        self.assertEqual(self.events, [])
