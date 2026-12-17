"""West Field stall. Only Zig owns the menu, money and item instances."""
import math
import re
import struct

from .inventory import inventory
from .world import ProtocolError, WEST_FIELD

REQUEST = struct.Struct("!BIIBQI16s")
STALL = struct.Struct("!Qfff")
RESULTS = ("ok", "stale", "unavailable", "distant", "poor", "full", "replayed", "conflict")


def menu(data):
    offset = STALL.size

    def label():
        nonlocal offset
        length = data[offset]
        offset += 1
        raw = data[offset:offset+length]
        if not 1 <= length <= 64 or len(raw) != length or min(raw) < 32 or 127 in raw:
            raise ProtocolError("Invalid vendor label")
        offset += length
        return raw.decode("utf8")

    try:
        actor, *position = STALL.unpack_from(data)
        if not actor or not all(math.isfinite(v) for v in position):
            raise ProtocolError("Invalid vendor")
        name = label()
        offers = []
        for number in range(1, 4):
            price, = struct.unpack_from("!H", data, offset)
            offset += 2
            if price == 0:
                raise ProtocolError("Invalid price")
            offers.append(dict(offer=str(number), price=price, name=label()))
        if offset != len(data):
            raise ProtocolError("Trailing offers")
        return dict(vendor=str(actor), position=position, name=name, offers=offers)
    except (UnicodeError, IndexError, struct.error) as exc:
        raise ProtocolError("Invalid menu") from exc


def identifier(value, bits):
    if (not isinstance(value, str) or not re.fullmatch("[1-9][0-9]{0,19}", value)
            or int(value) >= 1 << bits):
        raise ValueError("Invalid shop reference")
    return int(value)


def shop(world, body):
    seq, action = body.get("sequence"), body.get("action")
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or type(seq) is not int or not 1 <= seq <= 0x7fffffff
            or action not in ("browse", "buy", "sell")):
        raise ValueError("Invalid shop intent")
    fields = {"ask", "session", "sequence", "action"}
    target = selector = 0
    operation = bytes(16)
    if action != "browse":
        key = "offer" if action == "buy" else "item"
        fields.update(("vendor", key, "operation"))
        target = identifier(body.get("vendor"), 64)
        selector = identifier(body.get(key), 32)
        token = body.get("operation")
        if not isinstance(token, str) or not re.fullmatch("[0-9a-f]{32}", token) or token == "0"*32:
            raise ValueError("Invalid trade operation")
        operation = bytes.fromhex(token)
    if set(body) - fields:
        raise ValueError("Unexpected shop fields")
    request = REQUEST.pack(0xe3, world.nonce, seq, ("browse", "buy", "sell").index(action),
                           target, selector, operation)
    world.send(50, request)
    ack = world.receive(51)
    if len(ack) <= REQUEST.size or not ack.startswith(request) or ack[REQUEST.size] >= len(RESULTS):
        raise ProtocolError("Invalid shop acknowledgement")
    status = RESULTS[ack[REQUEST.size]]
    data = ack[REQUEST.size+1:]
    result = dict(sequence=seq, action=action, result=status)
    if action == "browse" and status == "ok":
        return dict(result, **menu(data))
    if data:
        raise ProtocolError("Unexpected shop data")
    if action != "browse":
        result.update(inventory(world), operation=operation.hex(), vendor=str(target))
        result[key] = str(selector)
    return result
