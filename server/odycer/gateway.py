"""Short-lived HTTP handles for UO transports. No Unreal tickets or local hero writes."""
import re
import secrets
import threading
import time

from .world import WEST_FIELD, World
from .quest import interact
from .crypt import command as crypt_command
from .inventory import consume, equipment, inventory, titles, achievements
from .kits import CLASSES
from .combat import ATTACKS, PRIMARY, cast_result, loot
from .shop import shop


class Link:
    def __init__(self, world):
        self.world = world
        self.lock = threading.Lock()
        self.last = time.monotonic()
        self.input_id = 0
        self.quest_id = 0
        self.gear_id = 0
        self.title_id = 0
        self.public_title = ""
        self.attack_id = 0
        self.loot_id = 0
        self.food_id = 0
        self.shop_id = 0
        self.crypt_id = 0
        self.party_id = 0

    def snapshot(self):
        # JSON numbers cannot carry arbitrary 64-bit entity identifiers.
        return {"actor": str(self.world.runtime), "position": self.world.position,
                **({"vitals": self.world.vitals} if self.world.zone == WEST_FIELD else {}),
                "npcs": self.world.npcs,
                "creatures": self.world.creatures,
                "sequence": self.input_id, "generation": str(self.world.generation),
                "peers": [{"actor": str(actor), "position": pos}
                          for actor, pos in self.world.players.items() if actor != self.world.runtime]}

    def dispatch(self, path, body):
        world = self.world
        if path == "/shop":
            seq = body.get("sequence")
            if type(seq) is not int or seq <= self.shop_id:
                raise ValueError
            reply = shop(world, body)
            self.shop_id = seq
            return reply
        if path == "/consume":
            seq = body.get("sequence")
            if (type(seq) is not int or seq <= self.food_id
                    or set(body) - {"ask", "session", "sequence", "item", "operation"}):
                raise ValueError
            reply = consume(world, seq, body.get("item"), body.get("operation"))
            self.food_id = seq
            return reply
        if path == "/loot":
            seq = body.get("sequence")
            if (type(seq) is not int or seq <= self.loot_id
                    or set(body) - {"ask", "session", "sequence", "target"}):
                raise ValueError
            reply = loot(world, seq, body.get("target"))
            self.loot_id = seq
            return reply
        if path == "/cast-result":
            if set(body) - {"ask", "session", "sequence", "target"}:
                raise ValueError
            # The server binds a receipt to session, actor, sequence and target.
            # A later rejected intent must not invalidate an earlier cast.
            return cast_result(world, body.get("sequence"), body.get("target"))
        if path == "/attack":
            seq = body.get("sequence")
            skill = body.get("skill")
            if (type(seq) is not int or seq <= self.attack_id or not isinstance(skill, str) or skill not in ATTACKS
                    or set(body) - {"ask", "session", "sequence", "skill", "target"}):
                raise ValueError
            reply = ATTACKS[skill](world, seq, body.get("target"))
            self.attack_id = seq
            return reply
        if path == "/equipment":
            seq = body.get("sequence")
            if (type(seq) is not int or seq <= self.gear_id
                    or set(body) - {"ask", "session", "sequence", "action", "item"}):
                raise ValueError
            reply = equipment(world, seq, body.get("action"), body.get("item"))
            self.gear_id = seq
            return reply
        if path == "/crypt":
            seq = body.get("sequence")
            if type(seq) is not int or not self.crypt_id < seq <= 0x7fffffff:
                raise ValueError
            self.crypt_id = seq
            return crypt_command(world, body)
        if path == "/achievements":
            if set(body) - {"ask", "session"}:
                raise ValueError
            return achievements(world)
        if path == "/titles":
            seq = body.get("sequence")
            if (type(seq) is not int or seq <= self.title_id
                    or set(body) != {"ask", "session", "sequence", "action", "title"}):
                raise ValueError
            reply = titles(world, seq, body["action"], body["title"])
            self.title_id = seq
            return reply
        if path == "/inventory":
            if set(body) - {"ask", "session"}:
                raise ValueError
            return inventory(world)
        if path == "/quest":
            seq = body.get("sequence")
            if (type(seq) is not int or seq <= self.quest_id
                    or set(body) - {"ask", "session", "sequence", "action", "npc"}
                    or ("npc" in body and body["npc"] is None)):
                raise ValueError
            reply = interact(world, seq, body.get("action"), body.get("npc"))
            self.quest_id = seq
            return reply
        if path in ("/party", "/party/invite", "/party/accept", "/party/leave"):
            seq = body.get("sequence")
            if (not world.runtime or type(seq) is not int or seq <= self.party_id
                    or set(body) - {"ask", "session", "sequence", "target"}):
                raise ValueError
            if path == "/party":
                if "target" in body:
                    raise ValueError
                reply = world.party()
            elif path == "/party/invite":
                target = body.get("target")
                if not isinstance(target, str) or not re.fullmatch(r"[1-9][0-9]{0,19}", target):
                    raise ValueError
                reply = world.party_invite(int(target))
            elif path == "/party/accept":
                if "target" in body:
                    raise ValueError
                reply = world.party_accept()
            else:
                if "target" in body:
                    raise ValueError
                reply = world.party_leave()
            self.party_id = seq
            return reply
        if path == "/faction":
            if not world.runtime or set(body) - {"ask", "session"}:
                raise ValueError
            return world.faction() or {}
        if path == "/input":
            seq = body.get("sequence")
            if (not world.runtime or type(seq) is not int or not self.input_id < seq <= 0x7fffffff
                    or set(body) - {"ask", "session", "sequence", "dx", "dz"}):
                raise ValueError
            status = world.move(body.get("dx"), body.get("dz"))
            self.input_id = seq
            return dict(self.snapshot(), blocked=status == 2)
        if world.runtime:
            raise ValueError
        if path == "/heroes":
            return {"heroes": [dict(row, id=str(uid)) for uid, row in world.list_characters().items()]}
        if path == "/create":
            name = body.get("name")
            if set(body) - {"ask", "session", "name", "class"} or ("class" in body and body["class"] not in CLASSES):
                raise ValueError
            if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]{2,15}", name):
                raise ValueError
            return {"id": str(world.create(name, body.get("class", "warrior")))}
        if path == "/enter":
            uid = body.get("hero")
            if not isinstance(uid, str) or not re.fullmatch(r"[1-9][0-9]{0,19}", uid):
                raise ValueError
            if set(body) - {"ask", "session", "hero", "zone"}:
                raise ValueError
            if "zone" in body:
                if not isinstance(body["zone"], str) or not re.fullmatch("[0-9a-f]{64}", body["zone"]):
                    raise ValueError
                world.enter(int(uid), body["zone"])
                if world.zone != body["zone"]:
                    raise OSError("Unconfirmed terrain")
                entry = dict(self.snapshot(), zone=world.zone)
                if world.zone == WEST_FIELD:
                    # UI hint only. Zig still checks class, kit and cooldown on every intent.
                    primary = PRIMARY.get(world.hero_class)
                    entry["primary"] = primary[0] if primary else ""
                return entry
            world.enter(int(uid))
            return self.snapshot()
        raise ValueError


class Gateway:
    paths = ("/uo/login", "/uo/heroes", "/uo/create", "/uo/enter", "/uo/input",
             "/uo/quest", "/uo/inventory", "/uo/equipment", "/uo/attack", "/uo/cast-result", "/uo/loot",
             "/uo/consume", "/uo/shop", "/uo/logout",
             "/uo/party", "/uo/party/invite", "/uo/party/accept", "/uo/party/leave",
             "/uo/faction", "/uo/titles", "/uo/achievements", "/uo/crypt")

    def __init__(self, provider, manifest):
        self.provider = provider
        self.manifest = bytes.fromhex(manifest)
        if not provider or not provider.game_port or len(self.manifest) != 32:
            raise ValueError("World mode needs UO TLS endpoints and a SHA-256 asset manifest")
        self.links = {}
        self.lock = threading.Lock()
        self.stop = threading.Event()
        self.reaper = threading.Thread(target=self._expire, daemon=True)
        self.reaper.start()

    def _expire(self):
        while not self.stop.wait(1):
            with self.lock:
                entries = list(self.links.items())
            for key, link in entries:
                if self.stop.is_set():
                    break
                if link.lock.acquire(blocking=False):
                    try:
                        self._maintain(key, link)
                    finally:
                        link.lock.release()

    def _maintain(self, key, link):
        idle = time.monotonic() - link.last
        if idle > 60:
            self.remove(key)
        elif idle >= (1 if link.world.runtime else 4):
            # Loading can also stall UE between admission and the first tick.
            # Drain pending TLS snapshots while waiting for the heartbeat.
            # A transport keepalive must never extend the player's idle lease.
            try:
                link.world.send(254)
                if len(link.world.receive(253, 2)) != 10:
                    self.remove(key)
            except OSError:
                self.remove(key)

    def close(self):
        self.stop.set()
        self.reaper.join()
        with self.lock:
            keys = list(self.links)
        for key in keys:
            self.remove(key)

    def remove(self, key):
        with self.lock:
            link = self.links.pop(key, None)
        if link:
            link.world.close()

    def login(self, name, password):
        world = World.connect(self.provider, name, password, self.manifest)
        key = secrets.token_urlsafe(32)
        with self.lock:
            if not self.stop.is_set() and len(self.links) < 64:
                self.links[key] = Link(world)
                return {"session": key}
        world.close()
        raise OSError("World transport unavailable")

    def decorate(self, link, path, result):
        # Called with the session lock. Publish only server-confirmed labels,
        # never IDs, ownership lists, or actors outside the recipient roster.
        with self.lock:
            if path == "/uo/titles":
                link.public_title = next((r["name"] for r in result["titles"]
                                          if r["id"] == result["active"]), "")
            elif path in ("/uo/enter", "/uo/input") and link.world.zone == WEST_FIELD:
                visible = {str(other.world.runtime): other.public_title for other in self.links.values()
                           if other.public_title and other.world.zone == link.world.zone}
                for peer in result.get("peers", ()):
                    if peer["actor"] in visible:
                        peer["title"] = visible[peer["actor"]]

    def call(self, path, body, count_call):
        key = body.get("session")
        if not isinstance(key, str) or len(key) != 43:
            raise KeyError
        with self.lock:
            link = self.links[key]
        count_call(key)
        with link.lock:
            with self.lock:
                if self.links.get(key) is not link:
                    raise KeyError
            if time.monotonic() - link.last > 60:
                self.remove(key)
                raise KeyError
            if path == "/uo/logout":
                self.remove(key)
                return {}
            try:
                result = link.dispatch(path.removeprefix("/uo"), body)
                self.decorate(link, path, result)
            except OSError:
                self.remove(key)
                raise
            link.last = time.monotonic()
            return result
