"""Broken Sky account gateway extension for native UO fixed-price escrow."""
import json
import re
import struct
import time

from plugins.professions import workshop
from odycer.gateway import Gateway as BaseGateway
from odycer.inventory import inventory
from odycer.shop import REQUEST, identifier
from odycer.world import ProtocolError, WEST_FIELD

PARCEL = struct.Struct("!QQIB")
ROW = struct.Struct("!QIIIIQBB")
RESULTS = ("ok", "stale", "unavailable", "poor", "full", "conflict", "busy", "unknown", "distant")
ACTIONS = ("browse", "post", "buy", "withdraw", "inbox", "claim")


def encode(world, body):
    seq, action = body.get("sequence"), body.get("action")
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or type(seq) is not int or not 1 <= seq <= 0x7fffffff or action not in ACTIONS):
        raise ValueError("Invalid auction intent")
    allowed = {"ask", "session", "sequence", "action"}
    target = selector = 0
    operation = bytes(16)
    if action in ("browse", "inbox"):
        allowed.add("before")
        if "before" in body:
            target = identifier(body["before"], 64 if action == "inbox" else 63)
    else:
        allowed.add("operation")
        op = body.get("operation")
        if not isinstance(op, str) or not re.fullmatch("[0-9a-f]{32}", op) or op == "0"*32:
            raise ValueError("Invalid auction operation")
        operation = bytes.fromhex(op)
        if action in ("post", "buy"):
            allowed.update(("quantity", "unit"))
            count, unit = body.get("quantity"), body.get("unit")
            if any(type(x) is not int or not 1 <= x <= 0x7fffffff for x in (count, unit)) or count*unit > 0x7fffffff:
                raise ValueError("Invalid auction price")
        if action == "post":
            allowed.add("item")
            selector = identifier(body.get("item"), 32)
            target = count << 32 | unit
        elif action == "claim":
            allowed.add("mail")
            target = identifier(body.get("mail"), 64)
        else:
            allowed.add("lot")
            target = identifier(body.get("lot"), 63)
            if action == "buy":
                selector = count*unit
    if set(body) - allowed:
        raise ValueError("Unexpected auction fields")
    return REQUEST.pack(0xe3, world.nonce, seq, 3+ACTIONS.index(action), target, selector, operation)


def page(data, before):
    if len(data) < 2 or data[0] > 3 or data[1] > 1 or (data[1] and data[0] != 3):
        raise ProtocolError("Invalid auction page")
    rows = []
    limit = int(before) if before else 1 << 63
    offset = 2
    for _ in range(data[0]):
        if offset + ROW.size > len(data):
            raise ProtocolError("Short auction row")
        lot, item, template, quantity, unit, until, mine, size = ROW.unpack_from(data, offset)
        offset += ROW.size
        raw = data[offset:offset+size]
        offset += size
        if (not 0 < lot < limit or not item or not 0 < quantity*unit <= 0x7fffffff
                or mine > 1 or not 0 < until < 1 << 63 or not 1 <= size <= 64
                or len(raw) != size or min(raw) < 32 or 127 in raw):
            raise ProtocolError("Invalid auction row")
        try:
            name = raw.decode("utf8")
        except UnicodeDecodeError as exc:
            raise ProtocolError("Invalid item name") from exc
        limit = lot
        rows.append(dict(lot=str(lot), item=str(item), template=str(template), quantity=quantity,
                         unit=unit, expires=str(until), mine=bool(mine), name=name))
    if offset != len(data):
        raise ProtocolError("Trailing auction data")
    return dict(listings=rows, more=bool(data[1]))


def inbox(data, before):
    if len(data) < 2 or data[0] > 3 or data[1] > 1 or (data[1] and data[0] != 3):
        raise ProtocolError("Invalid inbox page")
    offset, rows, seen = 2, [], {before}
    for _ in range(data[0]):
        if offset + PARCEL.size > len(data):
            raise ProtocolError("Short parcel")
        mail, silver, quantity, size = PARCEL.unpack_from(data, offset)
        offset += PARCEL.size
        raw = data[offset:offset+size]
        offset += size
        if (not mail or str(mail) in seen or not (quantity or silver) or quantity > 0x7fffffff
                or not 1 <= size <= 64 or len(raw) != size or min(raw) < 32 or 127 in raw):
            raise ProtocolError("Invalid parcel")
        seen.add(str(mail))
        try:
            name = raw.decode("utf8")
        except UnicodeDecodeError as exc:
            raise ProtocolError("Invalid parcel name") from exc
        rows.append(dict(mail=str(mail), amount=str(silver), quantity=quantity, name=name))
    if offset != len(data):
        raise ProtocolError("Trailing inbox data")
    return dict(parcels=rows, more=bool(data[1]))


def market(link, body):
    world = link.world
    request = encode(world, body)
    seq, action = body["sequence"], body["action"]
    if seq <= link.shop_id:
        raise ValueError("Stale economic sequence")
    link.shop_id = seq
    world.send(50, request)
    ack = world.receive(51)
    if len(ack) <= REQUEST.size or not ack.startswith(request) or ack[REQUEST.size] >= len(RESULTS):
        raise ProtocolError("Invalid auction acknowledgement")
    status = RESULTS[ack[REQUEST.size]]
    data = ack[REQUEST.size+1:]
    result = dict(sequence=seq, action=action, result=status)
    if action not in ("browse", "inbox"):
        result["operation"] = body["operation"]
    if status == "ok" and action == "browse":
        result.update(page(data, body.get("before")))
    elif status == "ok" and action == "inbox":
        result.update(inbox(data, body.get("before")))
    elif status == "ok" and action == "post":
        if len(data) != 8 or not 0 < int.from_bytes(data, "big") < 1 << 63:
            raise ProtocolError("Invalid escrow receipt")
        result["lot"] = str(int.from_bytes(data, "big"))
    elif data:
        raise ProtocolError("Unexpected auction data")
    if action in ("buy", "withdraw"):
        result["lot"] = body["lot"]
    if action == "claim":
        result["mail"] = body["mail"]
    # Every screen uses the selected character's fresh server inventory.
    result.update(inventory(world))
    return result


def rules(world, body):
    """Only Zig authorizes the authenticated actor. No client role or path is forwarded."""
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or set(body) - {"ask", "session", "template"}):
        raise ValueError
    write = "template" in body
    document = body.get("template", "")
    if not isinstance(document, str) or len(document) > 32768 or (write and not document):
        raise ValueError
    raw = document.encode("utf-8")
    if len(raw) > 32768:
        raise ValueError
    evening = False
    if write:
        try:
            data = json.loads(document)
        except RecursionError as exc:
            raise ValueError from exc
        evening = isinstance(data, dict) and "evening" in data
        if evening:
            validate_evening(data, len(raw))
        else:
            validate_template(document, write=True)
    # MessageType.admin_command (512), version, read/write, confirmed roster nonce.
    world.send(512, struct.pack("!BBI", 1, 2 if evening else write, world.nonce) + raw)
    reply = world.receive(512)
    if not 6 <= len(reply) <= 32774 or reply[0] != 1 or int.from_bytes(reply[2:6], "big") != world.nonce:
        raise ProtocolError("Invalid rules response")
    if reply[1]:
        return {"denied": True}
    try:
        document = reply[6:].decode("utf-8")
        if evening:
            data = json.loads(document)
            if (not isinstance(data, dict) or data.get("evening") != 1
                    or type(data.get("revision")) is not int
                    or not isinstance(data.get("rows"), list) or not data["rows"]):
                raise ValueError
        else:
            validate_template(document)
    except (ValueError, RecursionError) as exc:
        raise ProtocolError("Invalid rules template") from exc
    return {"template": document}


def validate_evening(data, size):
    scope = data.get("scope")
    if (size > 512 or type(data["evening"]) is not int or data["evening"] != 1
            or not isinstance(scope, dict) or set(scope) != {"context", "boss", "difficulty"}
            or scope["context"] not in ("general", "outdoor", "dungeon", "raid", "pvp")
            or any(type(scope[k]) is not int or scope[k] < 0 for k in ("boss", "difficulty"))
            or bool(scope["boss"]) != bool(scope["difficulty"])):
        raise ValueError
    if set(data) == {"evening", "scope"}:
        return
    if (set(data) != {"evening", "scope", "revision", "key", "value"}
            or type(data["revision"]) is not int or data["revision"] < 0
            or not isinstance(data["key"], str) or not data["key"]
            or (data["value"] is not None and type(data["value"]) is not int)):
        raise ValueError


def validate_template(document, write=False):
    try:
        data = json.loads(document)
    except RecursionError as exc:
        raise ValueError from exc
    expected = {"version", "values", "base_values"} if write else {"version", "values"}
    if (not isinstance(data, dict) or set(data) != expected
            or type(data["version"]) is not int or data["version"] != 1
            or not isinstance(data["values"], dict) or not data["values"]
            or any(type(v) is not int for v in data["values"].values())):
        raise ValueError
    if write and (not isinstance(data["base_values"], dict)
                  or data["base_values"].keys() != data["values"].keys()
                  or any(type(v) is not int for v in data["base_values"].values())):
        raise ValueError


def presence(world, action):
    """Only transport. Actor, party, timers and combat live on Zig."""
    if not world.runtime or not world.nonce or world.zone != WEST_FIELD:
        raise ValueError
    header = struct.pack("!BBI", 1, 3, world.nonce)
    world.send(512, header + action.encode("utf-8"))
    raw = world.receive(512)
    if not 6 <= len(raw) <= 774 or raw[0] != 1 or raw[2:6] != header[2:]:
        raise ProtocolError("Invalid presence response")
    if raw[1]:
        raise ValueError
    try:
        data = json.loads(raw[6:])
        if (not isinstance(data, dict) or type(data.get("target")) is not int
                or any(type(data.get(k)) is not bool for k in ("close", "kick", "afk", "combat"))):
            raise ValueError
        if "help_enabled" in data and type(data["help_enabled"]) is not bool:
            raise ValueError
        if action in ("help_on", "help_off") and data.get("help_enabled") is not (action == "help_on"):
            raise ValueError
        data["target"] = str(data["target"])
        return data
    except (ValueError, RecursionError) as exc:
        raise ProtocolError("Invalid presence document") from exc


class Gateway(BaseGateway):
    extensions = ("/uo/market", "/uo/professions", "/uo/rules", "/uo/presence")
    paths = BaseGateway.paths + extensions

    # Default outdoor delay plus one maintenance cycle and bounded TLS drain.
    departure_timeout = 13

    def before_admission(self, account_id):
        # Only the authenticated account can wait for its own explicit exit.
        # Combat and sanctions remain authoritative on the game server.
        with self.lock:
            pending = next((link for link in self.links.values()
                            if link.voluntary_exit and link.world.account_id == account_id), None)
        if pending and (not pending.departed.wait(self.departure_timeout) or not pending.closed_by_peer):
            raise OSError("World departure pending")

    def _maintain(self, key, link):
        if not link.evening:
            return super()._maintain(key, link)
        if not link.detached and time.monotonic() - link.last < 3:
            return
        try:
            # Keep TLS for combat. Heartbeats never renew the HTTP bearer.
            result = presence(link.world, "lost")
            link.detached = True
            if result["close"]:
                self.remove(key)
        except (ValueError, OSError):
            self.remove(key)

    def prepare_call(self, key, link, path):
        # An entered hero can log out before the first presence poll.
        if (path == "/uo/logout" and link.world.runtime and link.world.nonce
                and link.world.zone == WEST_FIELD and time.monotonic() - link.last <= 60):
            link.evening = True
        if not link.evening:
            return super().prepare_call(key, link, path)
        if link.retired or time.monotonic() - link.last > 60:
            raise KeyError
        if link.detached:
            try:
                if presence(link.world, "rejoin").get("deferred"):
                    raise KeyError
            except (ValueError, OSError) as exc:
                self.remove(key)
                raise KeyError from exc
            link.detached = False
        if path == "/uo/logout":
            link.voluntary_exit = link.retired = link.detached = True
            try:
                return presence(link.world, "leave")["close"]
            except (ValueError, OSError):
                return True
        return True

    def call(self, path, body, count_call):
        if path not in self.extensions:
            return super().call(path, body, count_call)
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
            self.prepare_call(key, link, path)
            try:
                if path == "/uo/presence":
                    action = body.get("action")
                    if (set(body) - {"ask", "session", "action"} or not isinstance(action, str)
                            or len(action.encode("utf-8")) > 192 or
                            (action not in ("poll", "safe", "cancel", "afk", "back", "help_on", "help_off", "yes", "no")
                             and not re.fullmatch(r"vote [1-9][0-9]{0,19} [^\x00-\x1f]+", action))):
                        raise ValueError
                    reply = presence(link.world, action)
                    link.evening = True
                    if reply["close"]:
                        self.remove(key)
                    elif reply["kick"]:
                        link.retired = link.detached = True
                        presence(link.world, "lost")
                elif path == "/uo/rules":
                    reply = rules(link.world, body)
                elif path == "/uo/professions":
                    reply = workshop(link.world, body, WEST_FIELD, ProtocolError)
                else:
                    reply = market(link, body)
            except OSError:
                self.remove(key)
                raise
            link.last = time.monotonic()
            return reply
