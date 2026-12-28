"""Transport attack and corpse pickup intents to the selected UO session."""
import re
import struct
import time

from .world import ProtocolError, WEST_FIELD

REQUEST = struct.Struct("!BIIQ")
REPLY = struct.Struct("!BIIQBIIQ")
RESULTS = ("ok", "stale", "invalid_target", "unavailable", "out_of_range",
           "obstructed", "cooldown", "defeated")


def request_packet(world, sequence, target, action):
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or type(sequence) is not int or not 1 <= sequence <= 0x7fffffff
            or not isinstance(target, str) or not re.fullmatch("[1-9][0-9]{0,19}", target)
            or int(target) >= 2**64):
        raise ValueError("Invalid combat intent")
    return REQUEST.pack(action, world.nonce, sequence, int(target))


PICKUP = ("ok", "stale", "invalid_target", "unavailable", "out_of_range",
          "obstructed", "empty", "already_looted", "not_owner")


def loot(world, sequence, target):
    request = request_packet(world, sequence, target, 2)
    world.send(40, request)
    packet = world.receive(44, 10)
    if len(packet) != REQUEST.size + 1 or not packet.startswith(request) or packet[-1] >= len(PICKUP):
        raise ProtocolError("Invalid pickup result")
    return dict(sequence=sequence, target=target, result=PICKUP[packet[-1]])


def hew(world, sequence, target):
    return _strike(world, sequence, target, 1)


def quick_shot(world, sequence, target):
    return _strike(world, sequence, target, 3)


def dawn_spark(world, sequence, target):
    return _strike(world, sequence, target, 4)


def twin_cut(world, sequence, target):
    first = _strike(world, sequence, target, 5)
    if first["result"] not in ("ok", "defeated"):
        return first
    first["hits"] = [first["damage"]]
    if first["result"] == "defeated":
        return first
    # Zig schedules the second hit independently. This only reads its receipt.
    time.sleep(.18)
    for _ in range(25):
        second = _strike(world, sequence, target, 0x85)
        if second["result"] == "pending":
            time.sleep(.05)
            continue
        if second["result"] in ("ok", "defeated"):
            second["hits"] = [first["damage"], second["damage"]]
            second["damage"] = sum(second["hits"])
            return second
        first["interrupted"] = second["result"]
        return first
    raise ProtocolError("Missing second cut receipt")


def rune_bolt(world, sequence, target):
    return _strike(world, sequence, target, 6)


def cast_result(world, sequence, target):
    return _strike(world, sequence, target, 0x86)


def mending_light(world, sequence, target):
    return _support(world, sequence, target, 7)


def mend_result(world, sequence, target):
    return _support(world, sequence, target, 0x87)


def interpose(world, sequence, target):
    return _support(world, sequence, target, 8)


def guard_result(world, sequence, target):
    return _support(world, sequence, target, 0x88)


def _support(world, sequence, target, action):
    request = request_packet(world, sequence, target, action)
    world.send(40, request)
    packet = world.receive(44, 10)
    if len(packet) != REPLY.size or not packet.startswith(request):
        raise ProtocolError("Mismatched support receipt")
    _, _, _, _, status, amount, hp, xp = REPLY.unpack(packet)
    if status > len(RESULTS) or status == 7 or xp:
        raise ProtocolError("Invalid support receipt")
    result = "pending" if status == len(RESULTS) else RESULTS[status]
    reply = dict(sequence=sequence, target=target, result=result)
    if result == "ok":
        if not 1 <= amount <= 65535:
            raise ProtocolError("Invalid support amount")
        if action == 0x87 and hp > amount:
            reply.update(healed=amount, hp=hp)
        elif action == 0x88 and not hp:
            reply["prevented"] = amount
        else:
            raise ProtocolError("Inconsistent support receipt")
    elif amount or hp:
        raise ProtocolError("Unconfirmed support carried state")
    return reply


PRIMARY = {
    "mage": ("sk_rune_bolt", rune_bolt),
    "warrior": ("sk_hew", hew),
    "ranger": ("sk_quick_shot", quick_shot),
    "healer": ("sk_dawn_spark", dawn_spark),
    "adventurer": ("sk_twin_cut", twin_cut),
}
ATTACKS = dict(PRIMARY.values())
ATTACKS["sk_mending_light"] = mending_light
ATTACKS["bs_interpose"] = interpose


def _strike(world, sequence, target, action):
    request = request_packet(world, sequence, target, action)
    world.send(40, request)
    packet = world.receive(44, 10)
    if len(packet) != REPLY.size or not packet.startswith(request):
        raise ProtocolError("Mismatched combat result")
    _, _, _, _, status, damage, hp, xp = REPLY.unpack(packet)
    if action in (6, 0x85, 0x86) and status == len(RESULTS) and not (damage or hp or xp):
        return dict(sequence=sequence, target=target, result="pending")
    if action == 6 and status in (0, 7):
        raise ProtocolError("Rune Bolt resolved before launch")
    if status >= len(RESULTS):
        raise ProtocolError("Unknown combat result")
    result = RESULTS[status]
    reply = dict(sequence=sequence, target=target, result=result)
    if result in ("ok", "defeated"):
        if not damage or (hp == 0) != (result == "defeated"):
            raise ProtocolError("Inconsistent health result")
        reply.update(damage=damage, hp=hp, xp=str(xp))
    elif damage or hp or xp:
        raise ProtocolError("Combat refusal carried state")
    return reply
