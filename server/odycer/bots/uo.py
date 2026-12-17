"""Drive two disposable characters via the existing loopback accounts gateway."""
from contextlib import ExitStack
from getpass import getpass
import math
import hashlib
import json
from pathlib import Path
import time

from ..client import LocalAccount, compatible_zone, ZONE_MAP_SHA256
from ..catalog import welcome as welcome_templates
from ..zone import validate, read_catalog

GRID = "620fce723bb383f68b4d535eb60140e7cb28c35c70b0b4cdb250ae67350eeeaf"


def welcome_reward():
    docs = welcome_templates(read_catalog())
    reward = docs["templates/quests/bs_q_the_reeves_welcome.json"]["rewards"]
    items = {row["item_id"]: row["quantity"] for row in reward["items"]}
    return [str(reward["experience"]), str(reward["gold"]),
            items["bs_it_reeves_badge"], items["bs_it_millwheel_loaf"]]


def grid_route(path):
    if Path(path).stat().st_size > 4_000_000:
        raise ValueError("Oversized grid")
    raw = Path(path).read_bytes()
    project = Path(__file__).resolve().parents[3] / "game/BrokenSky.uproject"
    if hashlib.sha256(raw).hexdigest() != GRID or not compatible_zone(project):
        raise ValueError("Unexpected grid or map")
    spots = read_catalog()["npc_spots"]
    anchors = [spots[k]["cm"] for k in ("npc_hegga", "npc_maera")]
    route = validate(json.loads(raw), anchors, ZONE_MAP_SHA256)
    return [(round(x*2), round(z*2)) for x, _, z in route]


class Pilot:
    def __init__(self, account, hero, route=None, phase="offered"):
        self.account = account
        self.name = hero
        owned = account.call("heroes")["heroes"]
        uid, = [row["id"] for row in owned if row["name"] == hero]
        self.uid = uid
        self.route, self.cursor = route, 0
        self.view = account.call("enter", hero=uid, **({"zone": GRID} if route else {}))
        if route and self.view.get("zone") != GRID:
            raise RuntimeError("Grid admission mismatch")
        self.actor = self.view["actor"]
        self.inputs = self.quests = 0
        self.journal = self.intent("journal", phase)

    def intent(self, action, expected):
        fields = {}
        if self.route and action != "journal":
            template = {"accept": "bs_npc_hegga", "talk": "bs_npc_maera"}[action]
            contact, = [npc for npc in self.view["npcs"] if npc["template"] == template]
            fields["npc"] = contact["actor"]
        self.quests += 1
        reply = self.account.call("quest", action=action, sequence=self.quests, **fields)
        if reply["result"] != "ok" or reply["phase"] != expected:
            raise RuntimeError(f"{self.name}: {action} refused or unexpected phase")
        return reply

    def offset(self):
        x, _, z = self.view["position"]
        tx, tz = self.journal["point"]
        return tx - x, tz - z

    def step(self):
        x, z = self.offset()
        dx = dz = 0
        guided = self.route and self.journal["phase"] == "active"
        if guided:
            px, _, pz = self.view["position"]
            cell = (math.floor(px*2+.5), math.floor(pz*2+.5))
            while self.cursor < len(self.route) and cell == self.route[self.cursor]:
                self.cursor += 1
            if self.cursor < len(self.route):
                tx, tz = self.route[self.cursor]
                dx, dz = tx-cell[0], tz-cell[1]
                if abs(dx)+abs(dz) != 1:
                    raise RuntimeError("Left the validated grid route")
            elif math.hypot(x, z) > 2.8:
                raise RuntimeError("Target outside interaction radius")
        elif math.hypot(x, z) > 2:
            if abs(x) >= abs(z):
                dx = 1 if x > 0 else -1
            else:
                dz = 1 if z > 0 else -1
        self.inputs += 1
        self.view = self.account.call("input", sequence=self.inputs, dx=dx, dz=dz)
        if self.view["actor"] != self.actor or self.view["blocked"]:
            raise RuntimeError(f"{self.name}: actor changed or movement blocked")
        if guided:
            return self.cursor == len(self.route) and math.hypot(*self.offset()) <= 2.8
        return math.hypot(*self.offset()) <= 2

    def sees(self, other):
        return any(row["actor"] == other.actor for row in self.view["peers"])


def welcome(pair, limit=1200, pause=time.sleep):
    first, second = pair
    if first.actor == second.actor:
        raise RuntimeError("Two distinct actors required")
    start = time.monotonic()
    events = []
    for action, expected in (("accept", "active"), ("talk", "completed")):
        while time.monotonic() - start < limit:
            ready = [pilot.step() for pilot in pair]
            if all(ready) and first.sees(second) and second.sees(first):
                break
            pause(0.1)
        else:
            raise TimeoutError("No shared rendezvous")
        for pilot in pair:
            pilot.journal = pilot.intent(action, expected)
            events.append({"actor": pilot.name, "action": action, "phase": expected})
    for pilot in pair:
        latest = pilot.intent("journal", "completed")
        if any(latest[key] != pilot.journal[key] for key in ("xp", "silver", "badges", "loaves")):
            raise RuntimeError("Reward snapshot mismatch")
    return dict(mode="uo", status="passed", events=events,
                inputs=[p.inputs for p in pair], seconds=round(time.monotonic() - start, 2))


def snapshot(pilot):
    return dict(hero=pilot.uid, position=pilot.view["position"],
                reward=[pilot.journal[k] for k in ("xp", "silver", "badges", "loaves")])


def exercise(config, login, route=None, pause=time.sleep):
    expected = welcome_reward()
    for phase in ("offered", "completed"):
        with ExitStack() as stack:
            pair = []
            for index, role in enumerate(("guardian", "scout")):
                account = login(index)
                stack.callback(account.call, "logout")
                pair.append(Pilot(account, config[role], route, phase))
            if phase == "offered":
                report = welcome(pair, config["max_seconds"], pause)
                before = [snapshot(p) for p in pair]
                if any(row["reward"] != expected for row in before):
                    raise RuntimeError("Unexpected welcome reward")
            else:
                for pilot, saved in zip(pair, before):
                    after = snapshot(pilot)
                    if (after["hero"] != saved["hero"] or after["reward"] != saved["reward"]
                            or not math.dist(after["position"], saved["position"]) <= .01):
                        raise RuntimeError("Reconnect mismatch")
    report["reconnected"] = [p.name for p in pair]
    report["rewards"] = [row["reward"] for row in before]
    return report


def run(config, port, grid=None):
    route = grid_route(grid) if grid else None
    credentials = [(input(f"{name} UO login: "), getpass()) for name in
                   (config["guardian"], config["scout"])]
    if credentials[0][0] == credentials[1][0]:
        raise ValueError("Use separate disposable accounts")
    def login(index):
        user, password = credentials[index]
        account = LocalAccount(port)
        account.session = account.call("login", username=user, password=password)["session"]
        return account

    return exercise(config, login, route)
