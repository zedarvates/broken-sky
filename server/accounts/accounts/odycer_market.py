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
    if write:
        validate_template(document, write=True)
    # MessageType.admin_command (512), version, read/write, confirmed roster nonce.
    world.send(512, struct.pack("!BBI", 1, write, world.nonce) + raw)
    reply = world.receive(512)
    if not 6 <= len(reply) <= 32774 or reply[0] != 1 or int.from_bytes(reply[2:6], "big") != world.nonce:
        raise ProtocolError("Invalid rules response")
    if reply[1]:
        return {"denied": True}
    try:
        document = reply[6:].decode("utf-8")
        validate_template(document)
    except ValueError as exc:
        raise ProtocolError("Invalid rules template") from exc
    return {"template": document}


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


class Gateway(BaseGateway):
    extensions = ("/uo/market", "/uo/professions", "/uo/rules")
    paths = BaseGateway.paths + extensions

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
            if time.monotonic() - link.last > 60:
                self.remove(key)
                raise KeyError
            try:
                if path == "/uo/rules":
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
