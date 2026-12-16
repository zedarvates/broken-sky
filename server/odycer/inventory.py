"""Decode the selected character's native UO inventory view 5."""
import re
import struct

from .world import ProtocolError


HEADER = struct.Struct("!4sQI")
ITEM = struct.Struct("!IIB")
STATS = struct.Struct("!IIIBBBBII")


def decode(packet):
    if len(packet) < HEADER.size:
        raise ProtocolError("Missing inventory header")
    magic, silver, count = HEADER.unpack_from(packet)
    if magic != b"\xffIH\x02" or count > (len(packet) - HEADER.size) // (ITEM.size + STATS.size):
        raise ProtocolError("Unexpected inventory layout")
    offset = HEADER.size
    items = []
    seen = set()
    for _ in range(count):
        if offset + ITEM.size > len(packet):
            raise ProtocolError("Truncated inventory item")
        uid, template, length = ITEM.unpack_from(packet, offset)
        offset += ITEM.size
        if offset + length + STATS.size > len(packet):
            raise ProtocolError("Truncated inventory details")
        try:
            name = packet[offset:offset + length].decode("utf-8")
        except UnicodeDecodeError as exc:
            raise ProtocolError("Invalid item name") from exc
        offset += length
        quantity, durability, maximum, quality, kind, equipped, slot, healing, defense = STATS.unpack_from(packet, offset)
        offset += STATS.size
        if uid in seen or not quantity or equipped > 1:
            raise ProtocolError("Inconsistent inventory item")
        seen.add(uid)
        items.append(dict(id=str(uid), template=str(template), name=name, quantity=quantity,
                          durability=durability, maxDurability=maximum, quality=quality,
                          kind=kind, equipped=bool(equipped), slot=None if slot == 255 else slot,
                          healing=healing, defense=defense))
    if offset != len(packet):
        raise ProtocolError("Trailing inventory data")
    return {"silver": str(silver), "items": items}


def inventory(world):
    if not world.runtime or not world.nonce:
        raise ValueError("Enter the world first")
    world.send(50, struct.pack("!BBI", 0, 5, world.nonce))
    return decode(world.receive(51))


GEAR = struct.Struct("!BBIII")
ACTIONS = {"equip": 1, "unequip": 2}
REFUSALS = ("changed", "stale", "unavailable")


def equipment(world, sequence, action, item):
    if (not world.runtime or not world.nonce or type(sequence) is not int
            or not 1 <= sequence <= 0x7fffffff or not isinstance(action, str)
            or action not in ACTIONS or not isinstance(item, str)
            or not re.fullmatch("[1-9][0-9]{0,9}", item) or int(item) > 0xffffffff):
        raise ValueError("Invalid equipment intent")
    op = ACTIONS[action]
    world.send(50, GEAR.pack(0xe1, op, world.nonce, sequence, int(item)))
    ack = world.receive(51)
    if ack == bytes([op]):
        result = "ok"
    elif len(ack) == 3 and ack[:2] == b"\xffE" and ack[2] < len(REFUSALS):
        result = REFUSALS[ack[2]]
    else:
        raise ProtocolError("Unexpected equipment response")
    # Never infer the contents of the new bag, even on a successful ACK.
    bag = inventory(world)
    if result == "ok" and not any(row["id"] == item and row["equipped"] == (op == 1)
                                  for row in bag["items"]):
        raise ProtocolError("Equipment state did not match acknowledgement")
    return dict(bag, sequence=sequence, result=result)
