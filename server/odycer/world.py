"""One synchronous UO TLS session per player. Use from a single transport worker."""
import math
import os
import re
import secrets
import socket
import struct
import time

from .bridge import _login, _read
from .kits import CLASSES

WORLD = b"vates_carte"
NPC_TEMPLATES = ("bs_npc_hegga", "bs_npc_maera")
NPC_ROW = struct.Struct("!QBfffB")
WEST_FIELD = "27b6cccc1fadad28ee3f494a7b3c03fc9d811677dbc88e9dfa2094f34d3c2987"
CREATURE_ROW = struct.Struct("!QBfffIIH")
PROGRESS_ROW = struct.Struct("!IQII")


class ProtocolError(OSError):
    pass


def _position(values):
    if not all(math.isfinite(x) for x in values):
        raise ProtocolError("Invalid server position")
    return values


def contacts(packet, runtime, players):
    """Decode one complete NPC set, scoped to the movement recipient."""
    return population(packet, runtime, players, False)[0]


def population(packet, runtime, players, with_creatures):
    if len(packet) < 9:
        raise ProtocolError("Missing contact snapshot")
    owner, count = struct.unpack_from("!QB", packet)
    if owner != runtime or count > len(NPC_TEMPLATES):
        raise ProtocolError("Invalid contact scope")
    offset = 9
    seen = {runtime, *players}
    roles = set()
    result = []
    for _ in range(count):
        if offset + NPC_ROW.size > len(packet):
            raise ProtocolError("Truncated contact")
        uid, role, x, y, z, size = NPC_ROW.unpack_from(packet, offset)
        offset += NPC_ROW.size
        if (not uid or uid in seen or role in roles or role >= len(NPC_TEMPLATES)
                or not 1 <= size <= 64 or offset + size > len(packet)):
            raise ProtocolError("Invalid contact")
        try:
            name = packet[offset:offset+size].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ProtocolError("Invalid contact encoding") from exc
        if not name.isprintable():
            raise ProtocolError("Invalid contact name")
        offset += size
        seen.add(uid)
        roles.add(role)
        result.append(dict(actor=str(uid), template=NPC_TEMPLATES[role], name=name,
                           position=_position((x, y, z))))
    creatures = []
    if with_creatures:
        if offset == len(packet):
            raise ProtocolError("Missing creature snapshot")
        count = packet[offset]
        offset += 1
        if count > 3 or len(packet) - offset != count * CREATURE_ROW.size:
            raise ProtocolError("Invalid creature count")
        for uid, kind, x, y, z, hp, maximum, level in CREATURE_ROW.iter_unpack(packet[offset:]):
            if not uid or uid in seen or kind != 1 or not 1 <= hp <= maximum or not level:
                raise ProtocolError("Invalid creature")
            seen.add(uid)
            creatures.append(dict(actor=str(uid), template="bs_cr_driftstone",
                                  position=_position((x, y, z)), hp=hp, maximum=maximum, level=level))
    elif offset != len(packet):
        raise ProtocolError("Trailing contact data")
    return result, creatures


def _string(raw):
    if not 1 <= len(raw) <= 64:
        raise ValueError("Invalid string length")
    return bytes([len(raw)]) + raw


def characters(payload):
    if len(payload) < 2 or payload[0]:
        raise ProtocolError("Invalid character list")
    offset = 2
    result = {}
    try:
        for _ in range(payload[1]):
            uid, = struct.unpack_from("!Q", payload, offset)
            offset += 8
            if not uid or uid in result:
                raise ProtocolError("Invalid character ID")
            fields = {}
            for key in ("name", "race", "class"):
                size = payload[offset]
                offset += 1
                if not 1 <= size <= 64:
                    raise ProtocolError("Invalid character field")
                fields[key] = payload[offset:offset+size].decode("utf-8")
                offset += size
            fields["level"], = struct.unpack_from("!I", payload, offset)
            offset += 4
            result[uid] = fields
    except (IndexError, struct.error, UnicodeError):
        raise ProtocolError("Malformed character list") from None
    if offset != len(payload):
        raise ProtocolError("Trailing character data")
    return result


def _connect(provider, host, port):
    raw = socket.create_connection((host, port), timeout=5)
    try:
        return provider.context.wrap_socket(raw, server_hostname=host)
    except BaseException:
        raw.close()
        raise


def party_snapshot(payload):
    """Decode party_update(212): 31-byte header + up to five 30-byte records."""
    if len(payload) < 31 or payload[0] != 1:
        raise ProtocolError("Invalid party snapshot")
    revision = int.from_bytes(payload[1:9], "big")
    viewer = int.from_bytes(payload[9:17], "big")
    party_id = int.from_bytes(payload[17:21], "big")
    leader = int.from_bytes(payload[21:29], "big")
    rights, count = payload[29], payload[30]
    if count > 5 or len(payload) != 31 + count * 30:
        raise ProtocolError("Malformed party snapshot")
    members = []
    for index in range(count):
        off = 31 + index * 30
        uid = int.from_bytes(payload[off:off + 8], "big")
        role, flags = payload[off + 8], payload[off + 9]
        if not uid or any(m["id"] == str(uid) for m in members):
            raise ProtocolError("Invalid party member")
        member = {"id": str(uid), "role": role, "online": bool(flags & 1), "alive": bool(flags & 8)}
        if flags & 2:
            member["hp"] = int.from_bytes(payload[off + 10:off + 14], "big")
            member["hp_max"] = int.from_bytes(payload[off + 14:off + 18], "big")
        if flags & 4:
            member["position"] = _position([struct.unpack_from("!f", payload, off + 18 + 4 * i)[0] for i in range(3)])
        members.append(member)
    return {"revision": revision, "viewer": str(viewer), "party": str(party_id),
            "leader": str(leader), "rights": rights, "members": members}


def shop_balance(payload):
    """Selected shop snapshot 114. Only the balance crosses the HTTP boundary."""
    if len(payload) < 12:
        raise ProtocolError("Incomplete shop snapshot")
    gems, count = struct.unpack_from("!QI", payload)
    if count > 32:
        raise ProtocolError("Too many pending shop actions")
    pos = 12
    for _ in range(count):
        if pos + 4 > len(payload):
            raise ProtocolError("Incomplete action length")
        length, = struct.unpack_from("!I", payload, pos)
        pos += 4
        if not length or length > len(payload) - pos:
            raise ProtocolError("Invalid pending action length")
        try:
            payload[pos:pos + length].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ProtocolError("Invalid pending action") from exc
        pos += length
    if pos != len(payload):
        raise ProtocolError("Trailing shop data")
    return str(gems)


def faction_sync(payload):
    """Decode standing_sync(240): [1B len][faction UTF-8][4B standing BE][name UTF-8]."""
    if len(payload) < 6 or payload[0] == 0:
        raise ProtocolError("Invalid faction sync")
    n = payload[0]
    if len(payload) < 1 + n + 4:
        raise ProtocolError("Truncated faction sync")
    try:
        faction_id = payload[1:1 + n].decode("utf-8")
        name = payload[5 + n:].decode("utf-8")
    except UnicodeDecodeError as exc:
        raise ProtocolError("Invalid faction text") from exc
    if not faction_id or not faction_id.isprintable() or not name or not name.isprintable():
        raise ProtocolError("Invalid faction text")
    standing = int.from_bytes(payload[1 + n:5 + n], "big", signed=True)
    return {"faction": faction_id, "standing": standing, "name": name}


class World:
    def __init__(self, stream):
        self.stream = stream
        self.account_id = None
        self._admitted = False
        self.runtime = self.nonce = self.sequence = self.generation = 0
        self.players = {}
        self.npcs = []
        self.creatures = []
        self.vitals = None
        self.position = None
        self.zone = None
        self.transit = None
        self.mounts = {}
        self.west_layout = 5
        self.inviter = None
        self.character = 0
        self.crypt_reward = None
        self.hero_class = None
        self.party_view = None
        self.party_revision = 0
        self.faction_view = None
        self.shop_gems = None

    @classmethod
    def connect(cls, provider, username, password, manifest, *, before_admission=None):
        if not provider.game_port or len(manifest) != 32:
            raise ValueError("Game endpoint and SHA-256 manifest required")
        user, secret = username.encode("ascii"), password.encode("utf-8")
        if not 3 <= len(user) <= 32 or not 6 <= len(secret) <= 128:
            raise ValueError("Invalid login size")
        with _connect(provider, provider.host, provider.port) as login:
            identity = _login(login, user, secret)
        if not identity:
            raise PermissionError("Login refused")
        player, token = identity
        if before_admission is not None:
            before_admission(player)
        session = cls(_connect(provider, provider.game_host, provider.game_port))
        try:
            proof = struct.pack("!H", len(token)) + token
            session.send(1, b"\x051.0.0\x00\x01\x02" + proof + manifest)
            prefix = struct.pack("!BQ", 1, player)
            hello = session.receive(2)
            if len(hello) != 11 or hello[:9] != prefix:
                raise ProtocolError("Game handshake refused")
            if len(session.receive(95)) != 64:
                raise ProtocolError("Invalid resume token")
            session.send(13, proof)
            reply = session.receive(14)
            if len(reply) != 49 or reply[:9] != prefix:
                raise ProtocolError("Game admission refused")
            session.account_id = player
            session._admitted = True
            return session
        except BaseException:
            session.close()
            raise

    def close(self, *, wait_for_peer=False):
        closed_by_peer = False
        # A player may leave the character list before an actor is selected.
        if self._admitted or self.runtime:
            self._admitted = False
            self.runtime = 0
            try:
                self.stream.settimeout(0.5)
                self.stream.sendall(struct.pack("!IH", 2, 3))
                if wait_for_peer:
                    # Permission to leave precedes Zig's final save and unregister.
                    deadline = time.monotonic() + 2
                    while (remaining := deadline - time.monotonic()) > 0:
                        self.stream.settimeout(remaining)
                        if not self.stream.recv(65536):
                            closed_by_peer = True
                            break
            except OSError:
                pass
        self.stream.close()
        return closed_by_peer

    def send(self, opcode, data=b""):
        self.stream.settimeout(4)
        self.stream.sendall(struct.pack("!IH", 2 + len(data), opcode) + data)

    def receive(self, expected, timeout=10):
        deadline = time.monotonic() + timeout
        while True:
            length, opcode = struct.unpack("!IH", _read(self.stream, 6, deadline))
            if not 2 <= length <= 65536:
                raise ProtocolError("Invalid game frame")
            data = _read(self.stream, length - 2, deadline)
            if opcode == 301 and len(data) == 12:
                inviter, party = struct.unpack("!QI", data)
                if inviter and party and inviter != self.runtime:
                    self.inviter = str(inviter)
            if opcode == 288 and len(data) >= 26:
                copy_id, gold, xp, items = struct.unpack_from("!QQQH", data)
                if copy_id and not items and len(data) == 26:
                    self.crypt_reward = (copy_id, gold, xp)
            if opcode == 587 and self.runtime:
                if not self.roster(data):
                    continue
            if opcode == 212 and self.runtime:
                try:
                    view = party_snapshot(data)
                except ProtocolError:
                    continue
                if view["revision"] >= self.party_revision:
                    if view["members"]:
                        self.inviter = None
                    elif self.inviter:
                        view["inviter"] = self.inviter
                    self.party_view = view
                    self.party_revision = view["revision"]
                if expected == 212:
                    return data
                continue
            # standing_sync is pushed right after character_select, before
            # self.runtime is assigned, so capture it regardless of runtime.
            if opcode == 114:
                try:
                    self.shop_gems = shop_balance(data)
                except ProtocolError:
                    self.shop_gems = None
                continue
            if opcode == 240:
                try:
                    self.faction_view = faction_sync(data)
                except ProtocolError:
                    continue
                continue
            if opcode == expected:
                return data

    def _party_intent(self, opcode, payload=b""):
        if not self.runtime:
            raise ProtocolError("No active party session")
        self.send(opcode, payload)
        return self.party()

    def party_invite(self, target):
        if not isinstance(target, int) or not 0 < target <= 0xffffffffffffffff or target == self.runtime:
            raise ProtocolError("Invalid party target")
        return self._party_intent(188, struct.pack("!Q", target))

    def party_accept(self):
        return self._party_intent(210)

    def party_leave(self):
        return self._party_intent(211)

    def party(self):
        if not self.runtime:
            raise ProtocolError("No active party session")
        # Heartbeats bypass the world queue and can overtake a snapshot.
        # The clock echo shares the queue with party updates. Wait for this
        # request's echo so that an earlier push cannot finish the read.
        previous = self.party_view
        stamp = struct.pack("!Q", time.time_ns() // 1_000_000)
        self.send(212)
        self.send(9, stamp)
        echo = self.receive(9, 4)
        if (len(echo) != 16 or echo[:8] != stamp or self.party_view is None
                or self.party_view is previous):
            raise ProtocolError("Missing party acknowledgement")
        return self.party_view

    def faction(self):
        if not self.runtime:
            raise ProtocolError("No active faction session")
        return self.faction_view

    def list_characters(self):
        self.send(23)
        return characters(self.receive(23))

    def create(self, name, hero_class="warrior"):
        if self.runtime:
            raise ValueError("Already in world")
        if hero_class not in (*CLASSES, "warrior"):
            raise ValueError("Unknown starting class")
        self.send(20, _string(name.encode("utf-8")) + _string(b"human") + _string(hero_class.encode("ascii")) + b"\0")
        reply = self.receive(20, 30)
        if len(reply) != 9 or reply[8] or not any(reply[:8]):
            raise ProtocolError("Character creation refused")
        return int.from_bytes(reply[:8], "big")

    def enter(self, uid, zone=None):
        if zone is not None and (not isinstance(zone, str) or not re.fullmatch("[0-9a-f]{64}", zone)):
            raise ValueError("Expected lowercase terrain SHA-256")
        if self.runtime:
            raise ValueError("Already in world")
        if zone == WEST_FIELD:
            configured = os.environ.get("BS_ODYCER_WEST_LAYOUT", "5")
            if configured not in ("4", "5", "6"):
                raise ProtocolError("Unsupported West Field layout")
            self.west_layout = int(configured)
        owned = self.list_characters()
        if uid not in owned:
            raise ValueError("Select an owned character before joining")
        selection = struct.pack("!Q", uid)
        if zone is not None:
            selection += bytes([2]) + bytes.fromhex(zone)
        deadline = time.monotonic() + 30
        while True:
            self.send(22, selection)
            if zone is not None and self.receive(22, deadline - time.monotonic()) != selection:
                raise ProtocolError("Terrain profile not acknowledged")
            data = self.receive(22, deadline - time.monotonic())
            if data != struct.pack("!QB", uid, 2):
                break
            time.sleep(0.1)
        if len(data) != 36 or int.from_bytes(data[:8], "big") != uid or not any(data[28:]):
            status = data[8] if len(data) == 9 else None
            raise ProtocolError(f"Character selection refused (size={len(data)}, status={status})")
        runtime = int.from_bytes(data[28:], "big")
        nonce = secrets.randbelow(0xffffffff) + 1
        request = struct.pack("!IQ", nonce, uid) + _string(WORLD)
        self.send(580, request)
        if self.receive(580) != b"\0" + request:
            raise ProtocolError("World selection refused")
        self.runtime, self.nonce = runtime, nonce
        self.zone = zone
        self.receive(587)
        self.move(0, 0)
        self.character = uid
        self.hero_class = owned[uid]["class"]
        return self.position

    def roster(self, data):
        if len(data) < 24:
            raise ProtocolError("Incomplete roster")
        version, world, owner, nonce, generation, count = struct.unpack_from("!BBQIQH", data)
        extended = version == 2 and self.zone == WEST_FIELD and self.west_layout == 6
        if (version, world, owner, nonce) != (2 if extended else 1, 9, self.runtime, self.nonce) or generation <= self.generation:
            return False
        if not 1 <= count <= 3275 or len(data) != 24 + count * (21 if extended else 20) or (extended and count > 64):
            raise ProtocolError("Invalid roster size")
        players = {}
        mounts = {}
        for uid, x, y, z, *extra in struct.iter_unpack("!QfffB" if extended else "!Qfff", data[24:]):
            if extra:
                if extra[0] > 2:
                    raise ProtocolError("Invalid public mount")
                mounts[uid] = extra[0]
            if not uid or uid in players:
                raise ProtocolError("Duplicate or empty runtime ID")
            players[uid] = _position((x, y, z))
        if owner not in players:
            raise ProtocolError("Roster missing recipient")
        if not self.generation:
            self.send(587, struct.pack("!BQI", 1, owner, nonce))
        self.players, self.generation, self.mounts = players, generation, mounts
        return True

    def move(self, dx, dz, destination=0, boarding=0):
        from .transit import intent, split
        if not self.runtime or any(type(n) is not int or n not in (-1, 0, 1) for n in (dx, dz)):
            raise ValueError("Expected two direction axes")
        layout = self.west_layout if self.zone == WEST_FIELD else 2 if self.zone is not None else 1
        suffix = intent(layout, destination, dx, dz, boarding)
        self.sequence += 1
        self.send(31, struct.pack("!BIIbb", layout, self.nonce, self.sequence, dx, dz) + suffix)
        ack = self.receive(31, 5)
        if len(ack) < 22 or (layout == 1 and len(ack) != 22):
            raise ProtocolError("Invalid input acknowledgement")
        version, status, nonce, sequence, x, y, z = struct.unpack_from("!BBIIfff", ack)
        if (version, nonce, sequence) != (layout, self.nonce, self.sequence) or status not in (0, 2):
            raise ProtocolError("Unexpected input acknowledgement")
        vitals = transit = None
        if layout == 6:
            ack, transit = split(ack)
        if layout >= 5:
            if len(ack) < 30 + PROGRESS_ROW.size:
                raise ProtocolError("Missing player progression")
            level, xp, required, cap = PROGRESS_ROW.unpack(ack[-PROGRESS_ROW.size:])
            if (not level or (not cap and required) or (cap and
                    (level > cap or (level == cap and (required or xp))
                     or (level < cap and (not required or xp >= required))))):
                raise ProtocolError("Invalid player progression")
            ack = ack[:-PROGRESS_ROW.size]
        if layout >= 4:
            if len(ack) < 30:
                raise ProtocolError("Missing player health")
            hp, maximum = struct.unpack("!II", ack[-8:])
            if maximum == 0 or hp > maximum:
                raise ProtocolError("Invalid player health")
            vitals = dict(hp=hp, maximum=maximum)
            if layout >= 5:
                # Match the journal representation, including legacy 64-bit totals.
                vitals.update(level=level, xp=str(xp), xp_to_next=required, max_level=cap)
            ack = ack[:-8]
        npcs, creatures = population(ack[22:], self.runtime, self.players, layout >= 4) if layout >= 2 else ([], [])
        self.position, self.npcs, self.creatures = _position((x, y, z)), npcs, creatures
        self.vitals, self.transit = vitals, transit
        return status
