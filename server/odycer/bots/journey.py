"""Private two-character West Field expedition. All movement and rewards belong to Zig."""
import hashlib
import json
import math
from pathlib import Path
import time

from ..catalog import read_catalog
from ..world import WEST_FIELD
from ..zone import validate, _segment
from . import jev
from .uo import welcome_reward
from ..client import ZONE_MAP_SHA256


def cell(p):
    return math.floor(p[0]*2+.5), math.floor(p[2]*2+.5)


def distance(a, b):
    return math.hypot(a[0]-b[0], a[2]-b[2])


def route(path):
    raw = Path(path).read_bytes()
    if hashlib.sha256(raw).hexdigest() != WEST_FIELD:
        raise ValueError("Wrong West Field bake")
    data = read_catalog()
    anchors = [data["npc_spots"][k]["cm"] for k in ("npc_hegga", "npc_maera")]
    via, = [s["cm"] for s in data["creatures"]["cr_driftstone"]["spawns"]
            if s["place"] == "pl_west_field"]
    return validate(json.loads(raw), anchors, ZONE_MAP_SHA256, via=via)


def spacing(signal, danger, history, lead):
    if danger or signal == "cover":
        return 0
    if signal != "scout" or history:
        return 1
    return lead


def approach(grid, start, target):
    """Return a short legal detour from the route to sword range, in metres."""
    x,z = cell(start)
    left,top = grid["low"]
    width = grid["width"]
    index = (z-top)*width + x-left
    path = _segment(grid, index, round(target[0]*100), round(target[2]*100), 155)
    if len(path) > 24:
        raise RuntimeError("Intercept would split the party")
    return [((i%width+left)/2, 0, (i//width+top)/2) for i in path]


class Member:
    def __init__(self, name, profile, folder):
        self.name, self.profile = name, profile
        self.path = folder / (name + ".json")
        self.memory = json.loads(self.path.read_text(encoding="utf-8")) if self.path.exists() else {
            "name": name, "temperament": profile["temperament"], "journeys": 0,
            "wounds": 0, "assists": 0, "damage": 0, "kills": 0, "places": []}
        if self.memory["name"] != name:
            raise ValueError("Unexpected memory owner")
        self.inputs = self.attacks = self.quests = self.index = 0
        self.spoken = set()

    def say(self, other, topic, text, record):
        if topic in self.spoken:
            return
        self.spoken.add(topic)
        line = dict(hero=self.name, ally=other.name, topic=topic, text=text)
        self.memory["dialogue"] = (self.memory.get("dialogue", []) + [line])[-12:]
        record("dialogue", **line)

    def remember(self, place):
        if place not in self.memory["places"]:
            self.memory["places"].append(place)
        tmp = self.path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.memory, indent=2, ensure_ascii=False), encoding="utf-8")
        tmp.replace(self.path)

    def send(self, command, **fields):
        return self.call("uo/" + command, session=self.handle, **fields)

    def enter(self, call, handle, uid):
        self.call, self.handle, self.uid = call, handle, uid
        self.view = self.send("enter", hero=str(uid), zone=WEST_FIELD)
        if self.view["zone"] != WEST_FIELD or self.view["primary"] != self.profile["skill"]:
            raise ValueError("Unexpected class or terrain")

    def interact(self, action):
        self.quests += 1
        args = {}
        if action != "journal":
            key = "bs_npc_hegga" if action == "accept" else "bs_npc_maera"
            npc, = [p for p in self.view["npcs"] if p["template"] == key]
            args["npc"] = npc["actor"]
        res = self.send("quest", action=action, sequence=self.quests, **args)
        if res["result"] != "ok":
            raise RuntimeError((action, res["result"]))
        return res

    def move(self, goal=None):
        here = cell(self.view["position"])
        dx, dz = (0, 0) if goal is None else tuple(a-b for a,b in zip(cell(goal),here))
        if abs(dx)+abs(dz) > 1:
            raise RuntimeError(("Off route", here, cell(goal)))
        self.inputs += 1
        last = self.view
        self.view = self.send("input", sequence=self.inputs, dx=dx, dz=dz)
        if self.view["blocked"] or self.view["actor"] != last["actor"]:
            raise RuntimeError(("Movement rejected", self.name, self.index))
        if self.view["vitals"]["hp"] < last["vitals"]["hp"]:
            self.memory["wounds"] += 1
        if not self.view["vitals"]["hp"]:
            raise RuntimeError("Hero fell")
        if goal is not None and cell(self.view["position"]) == cell(goal):
            self.index += 1


def recall(mage, knight, record):
    if "Maera" in knight.memory["places"] and knight.memory["wounds"]:
        knight.say(mage, "return", "Je me souviens de mes blessures sur la route de Maera. Je reprends la tête.", record)
        if mage.memory.get("last_care", {}).get("by") == knight.name:
            mage.say(knight, "return", "La dernière fois, c’est toi qui m’as soigné. À mon tour de veiller sur toi.", record)
        elif mage.memory.get("tended"):
            mage.say(knight, "return", "La dernière fois, je t’ai soignée. Cette fois, reste à portée de ma main.", record)
        elif mage.memory["assists"]:
            mage.say(knight, "return", "Je t’ai déjà couverte dans la plaine. Garde-moi une ligne de tir.", record)


def aftermath(team, before, target, record):
    """Compare two authoritative snapshots. Never award XP or write HP here."""
    after = [m.view["vitals"] for m in team]
    if any(v["level"] != old["level"] for v, old in zip(after, before)):
        return  # promotion can change both XP and HP
    gains = [int(v["xp"]) - int(old["xp"]) for v, old in zip(after, before)]
    if min(gains) <= 0:
        return
    record("shared_xp", target=target, gains={m.name:g for m,g in zip(team, gains)})
    for i, patient in enumerate(team):
        patient.memory["shared_xp"] = patient.memory.get("shared_xp", 0) + gains[i]
        net = after[i]["hp"] - before[i]["hp"]
        if not 0 < net <= 20:
            continue
        helper = team[1-i]
        helper.memory["tended"] = helper.memory.get("tended", 0) + 1
        patient.memory["last_care"] = dict(by=helper.name, net_hp=net, place="West Field")
        record("recovery", hero=patient.name, ally=helper.name, net_hp=net, target=target)
        thanks = (f"Merci, {helper.name}. Je sens la douleur refluer."
                  if patient.name == "Aldric" else "Mon bras tient de nouveau. Je peux lever mon bouclier.")
        patient.say(helper, "care", thanks, record)
        reply = ("Attends un instant. Je veux vérifier ton bandage." if helper.name == "Aldric"
                 else "Derrière mon bouclier, le temps que ta blessure se ferme.")
        helper.say(patient, "care", reply, record)
    if not any("care" in m.spoken for m in team):
        team[1].say(team[0], "victory", "Ta rune et ma lame. On commence à se comprendre.", record)
        team[0].say(team[1], "victory", "Alors gardons ce rythme, sans attirer toute la plaine.", record)


def adventure(call, sessions, grid, output, memory, *, use_jev=False, duration=960, fast=False):
    if not 900 <= duration <= 1150:
        raise ValueError("Duration outside private scenario budget")
    points = route(grid)
    field_grid = json.loads(Path(grid).read_bytes())
    specs = json.loads(Path(__file__).with_name("party.json").read_text(encoding="utf-8-sig"))
    memory.mkdir(exist_ok=True)
    team = [Member(n, specs[n], memory) for n in ("Aldric", "Lyra")]
    mage, knight = team
    for member, (key, uid) in zip(team, sessions, strict=True):
        member.enter(call, key, uid)
        if cell(member.view["position"]) != cell(points[0]):
            raise ValueError("Fresh heroes required")
    start = time.monotonic()
    events = output / "events.jsonl"
    frames = output / "frames.jsonl"
    def elapsed():
        return time.monotonic()-start

    def record(action, **data):
        row = dict(t=round(elapsed(), 3), action=action, **data)
        with events.open("a") as f:
            print(json.dumps(row), file=f)
        if action == "dialogue":
            minutes, seconds = divmod(int(row["t"]), 60)
            with (output / "dialogues.txt").open("a", encoding="utf-8") as f:
                print(f"{minutes:02}:{seconds:02}  {data['hero']} — {data['text']}", file=f)
        print(row, flush=True)

    def frame():
        with frames.open("a") as f:
            rows = {m.name: {k: m.view[k] for k in ("actor", "position", "npcs", "creatures", "vitals", "peers")} for m in team}
            print(json.dumps(dict(t=round(elapsed(), 3), actors=rows)), file=f)

    for m in team:
        m.move()
        if m.interact("journal")["phase"] != "offered" or m.interact("accept")["phase"] != "active":
            raise RuntimeError("Unexpected journal")
        m.remember("Hegga")
    record("accepted")
    recall(mage, knight, record)
    frame()
    signal = "close"
    calls = 0
    past = knight.memory["wounds"] + mage.memory["wounds"]
    def consult(report):
        nonlocal signal, calls
        injured = any(m.view["vitals"]["hp"] < m.view["vitals"]["maximum"] for m in team)
        enemies = sum(c["hp"] > 0 for c in knight.view["creatures"])
        together = distance(mage.view["position"], knight.view["position"]) < 2
        if use_jev and calls < 5:
            calls += 1
            reply = jev.formation(report, injured, enemies, together)
        else:
            reply = dict(source="local", signal="close")
        signal = reply["signal"]
        record("formation", **reply, report=report, threats=enemies, injured=injured,
               lead=spacing(signal, injured, past, knight.profile["lead"]))
        for m in team:
            m.memory["last_signal"] = signal

    def advance(i, gap):
        for attempt in range(8):
            time.sleep(.105)
            for m, target in ((knight,i), (mage,max(i-gap,mage.index))):
                m.move(points[m.index+1] if m.index < target else None)
            frame()
            if knight.index == i and mage.index >= i-gap:
                return
        raise RuntimeError(("No progress",i))

    def strike(m, target):
        m.attacks += 1
        res = m.send("attack", sequence=m.attacks, target=target, skill=m.profile["skill"])
        for _ in range(22):
            if res["result"] != "pending":
                break
            time.sleep(.14)
            res = m.send("cast-result", sequence=m.attacks, target=target)
        if res["result"] in ("out_of_range", "cooldown", "obstructed", "invalid_target"):
            return False
        if res["result"] not in ("ok", "defeated"):
            raise RuntimeError(("Attack failed", res["result"]))
        m.memory["damage"] += res["damage"]
        m.memory["kills"] += int(res["hp"] == 0)
        record("hit", hero=m.name, target=target, damage=res["damage"], remaining=res["hp"])
        if res["hp"] == 0:
            before = [member.view["vitals"] for member in team]
            for member in team:
                member.move()
            aftermath(team, before, target, record)
            frame()
        return True

    def defend(i):
        # The knight intercepts. The mage supports only against a mutually visible target.
        def sidestep(path):
            saved = knight.index
            for point in path:
                for _ in range(5):
                    time.sleep(.105)
                    knight.move(point)
                    mage.move()
                    frame()
                    if cell(knight.view["position"]) == cell(point):
                        break
                else:
                    raise RuntimeError("Intercept blocked")
            knight.index = saved

        trail = []
        for turn in range(45):
            candidates = [(distance(c["position"], knight.view["position"]), c["actor"])
                          for c in knight.view["creatures"] if c["hp"] and
                          any(t["actor"] == c["actor"] for t in mage.view["creatures"])]
            if not candidates or min(candidates)[0] > 5.5:
                if trail:
                    sidestep(trail[-2::-1])
                return
            reach, target = min(candidates)
            if not trail:
                record("intercept", hero=knight.name, index=i, target=target)
                pos = next(c["position"] for c in knight.view["creatures"] if c["actor"] == target)
                trail = approach(field_grid, knight.view["position"], pos)
                sidestep(trail[1:])
                continue
            if reach <= 2.45:
                if strike(knight, target):
                    if strike(mage, target):
                        mage.memory["assists"] += 1
                        knight.memory["assists"] += 1
                        record("cover", hero=mage.name, ally=knight.name, target=target)
            else:
                sidestep(trail[-2::-1])
                trail = []
                continue
            time.sleep(.25)
            for member in team:
                member.move()
                member.remember("West Field")
            frame()
        raise RuntimeError("Encounter stalled")

    consult("La voie est libre, ouvre la marche, je veille sur tes arrières.")
    final = len(points)-1
    for i in range(1, final+1):
        if elapsed() > 1200:
            raise TimeoutError("Adventure exceeded 20 minutes")
        if i == 150:
            consult("Le chemin se resserre. Je préfère qu'on reste à portée de voix.")
        if i == 365:
            consult("Des pierres se déplacent plus loin. Couvre-moi si elles approchent.")
        if i == 560:
            consult("Les sentinelles sont derrière nous. Passe devant, je surveille la piste.")
        if i == final-90:
            consult("Voici la fontaine, rejoignons ensemble la prévôte.")
        field = 390 <= i <= 535
        injured = any(m.view["vitals"]["hp"]*100 < m.profile["protect_at"]*m.view["vitals"]["maximum"] for m in team)
        gap = 3 if field else spacing(signal, injured, past, knight.profile["lead"])
        # A close formation keeps separate bodies on neighbouring cells.
        gap = 0 if i == final else max(1, gap)
        if not fast and not field:
            # Allocate the remaining walking time to open ground. Never delay in combat.
            remaining = final-i+1-(146 if i < 390 else 0)
            pace = min(1.2, (duration-elapsed())/remaining)
            time.sleep(max(0, pace-.11))
        advance(i,gap)
        if field:
            defend(i)
        if i%100 == 0:
            record("progress", step=i, hp=[m.view["vitals"]["hp"] for m in team])
    for m in team:
        care = m.memory.get("last_care")
        if care and "care" in m.spoken:
            ally = knight if m is mage else mage
            m.say(ally, "arrival", f"On y est, {care['by']}. Au milieu des pierres, après ton soin, j’ai su qu’on y arriverait.", record)
        res = m.interact("talk")
        if res["phase"] != "completed" or [res[k] for k in ("silver","badges","loaves")] != welcome_reward()[1:]:
            raise RuntimeError("Welcome reward mismatch")
        m.memory["journeys"] += 1
        m.memory["last_reward"] = {k:res[k] for k in ("xp","silver","badges","loaves","level")}
        m.remember("Maera")
        record("complete", hero=m.name, steps=m.index, **m.memory["last_reward"])
    return team


def main():
    """Connect only to two existing disposable profiles on a private loopback gateway."""
    import argparse
    from contextlib import ExitStack
    from getpass import getpass
    from ..client import LocalAccount

    parser = argparse.ArgumentParser(description=main.__doc__)
    parser.add_argument("--grid", required=True, type=Path)
    parser.add_argument("--port", type=int, default=7700)
    parser.add_argument("--record", type=Path, required=True)
    parser.add_argument("--memory", type=Path, required=True)
    parser.add_argument("--jev", action="store_true", help="Up to five paid anonymous situation assessments")
    args = parser.parse_args()
    if not 1 <= args.port <= 65535:
        parser.error("Invalid port")
    route(args.grid)
    args.record.mkdir(parents=True, exist_ok=False)
    credentials = [(input(f"{name} test login: "), getpass()) for name in ("Aldric","Lyra")]
    if credentials[0][0] == credentials[1][0]:
        parser.error("Separate accounts required")
    with ExitStack() as stack:
        clients = {}
        sessions = []
        for name, (user, password) in zip(("Aldric","Lyra"), credentials):
            account = LocalAccount(args.port)
            account.session = account.call("login",username=user,password=password)["session"]
            stack.callback(account.call,"logout")
            hero, = [r for r in account.call("heroes")["heroes"] if r["name"] == name]
            clients[account.session] = account
            sessions.append((account.session,hero["id"]))

        def call(path, session, **fields):
            return clients[session].call(path.removeprefix("uo/"), **fields)

        adventure(call,sessions,args.grid,args.record,args.memory,use_jev=args.jev)


if __name__ == "__main__":
    main()
