"""Decode the selected character's native UO inventory view 5."""
import re
import struct

from .world import ProtocolError, WEST_FIELD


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
    bag = decode(world.receive(51))
    # The independent shop snapshot may arrive during this very read.
    if isinstance(world.shop_gems, str):
        bag["gems"] = world.shop_gems
    return bag


GEAR = struct.Struct("!BBIII")
FOOD = struct.Struct("!BIII16s")
FOOD_RESULTS = ("ok", "stale", "unavailable", "full", "fighting", "eating", "replayed", "conflict")
ACTIONS = {"equip": 1, "unequip": 2}
REFUSALS = ("changed", "stale", "unavailable")


def consume(world, sequence, item, operation):
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or type(sequence) is not int or not 1 <= sequence <= 0x7fffffff
            or not isinstance(item, str) or not re.fullmatch("[1-9][0-9]{0,9}", item)
            or int(item) > 0xffffffff or not isinstance(operation, str)
            or not re.fullmatch("[0-9a-f]{32}", operation) or operation == "0"*32):
        raise ValueError("Invalid food intent")
    request = FOOD.pack(0xe2, world.nonce, sequence, int(item), bytes.fromhex(operation))
    world.send(50, request)
    ack = world.receive(51)
    if len(ack) != FOOD.size + 1 or not ack.startswith(request) or ack[-1] >= len(FOOD_RESULTS):
        raise ProtocolError("Invalid food acknowledgement")
    return dict(inventory(world), sequence=sequence, operation=operation,
                item=item, result=FOOD_RESULTS[ack[-1]])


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


def titles(world, sequence, action, title):
    op = {"list": 0, "equip": 1, "clear": 2}.get(action) if isinstance(action, str) else None
    if (not world.runtime or not world.nonce or type(sequence) is not int
            or not 0 < sequence <= 0xffffffff or op is None or type(title) is not int
            or not 0 <= title <= 0x7fffffff or (op == 1) != bool(title)):
        raise ValueError
    request = struct.pack("!BBIII", 0xe4, op, world.nonce, sequence, title)
    world.send(50, request)
    data = world.receive(51)
    if (len(data) < 16 or data[:14] != request or data[14] > 2 or data[15] > 32
            or (data[14] == 2 and data[15]) or (data[14] == 1 and op != 1)):
        raise ProtocolError("Invalid title response")
    pos, active, last = 16, 0, 0
    rows = []
    for _ in range(data[15]):
        if pos + 6 > len(data):
            raise ProtocolError("Truncated title")
        key, selected, size = struct.unpack_from("!IBB", data, pos)
        pos += 6
        if (not last < key <= 0x7fffffff or selected > 1 or (selected and active)
                or not 1 <= size <= 96 or pos + size > len(data)):
            raise ProtocolError("Invalid title row")
        try:
            label = data[pos:pos + size].decode()
        except UnicodeError as exc:
            raise ProtocolError("Invalid title encoding") from exc
        if not label.strip() or any(ord(c) < 32 for c in label):
            raise ProtocolError("Invalid title label")
        rows.append({"id": key, "name": label})
        if selected:
            active = key
        pos += size
        last = key
    if pos != len(data) or (op and not data[14] and active != title):
        raise ProtocolError("Inconsistent title response")
    return {"result": ("ok", "denied", "unavailable")[data[14]], "active": active, "titles": rows}


def achievements(world):
    if not world.runtime or not world.nonce:
        raise ValueError
    req = struct.pack("!BI", 0xe5, world.nonce)
    world.send(50, req)
    data = world.receive(51)
    if len(data) < 6 or data[:5] != req or data[5] > 5:
        raise ProtocolError("Invalid achievement response")
    pos, previous, rows, ids = 6, 0, [], set()
    for _ in range(data[5]):
        if pos + 15 > len(data):
            raise ProtocolError("Truncated achievement")
        category, key, progress, goal, earned, size = struct.unpack_from("!BIIIBB", data, pos)
        pos += 15
        if (not previous < category <= 5 or not 0 < key <= 0x7fffffff or key in ids
                or not progress <= goal <= 0x7fffffff or not goal or earned > 1
                or (earned and progress != goal) or not 0 < size <= 96 or pos + size > len(data)):
            raise ProtocolError("Invalid achievement")
        try:
            label = data[pos:pos + size].decode()
        except UnicodeError as exc:
            raise ProtocolError("Invalid reward text") from exc
        if not label.strip() or any(ord(c) < 32 for c in label):
            raise ProtocolError("Invalid reward label")
        rows.append(dict(category=category, title=key, progress=progress, goal=goal,
                         earned=bool(earned), reward=label))
        ids.add(key)
        previous = category
        pos += size
    if len(data) != pos:
        raise ProtocolError("Trailing achievement data")
    return {"achievements": rows} if rows else {}
