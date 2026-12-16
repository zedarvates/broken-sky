"""Decode the selected character's native UO inventory view 5."""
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
