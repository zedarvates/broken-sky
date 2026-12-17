"""Transport attack and corpse pickup intents to the selected UO session."""
import re
import struct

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


PRIMARY = {
    "warrior": ("sk_hew", hew),
    "ranger": ("sk_quick_shot", quick_shot),
    "healer": ("sk_dawn_spark", dawn_spark),
}
ATTACKS = dict(PRIMARY.values())


def _strike(world, sequence, target, action):
    request = request_packet(world, sequence, target, action)
    world.send(40, request)
    packet = world.receive(44, 10)
    if len(packet) != REPLY.size or not packet.startswith(request):
        raise ProtocolError("Mismatched combat result")
    _, _, _, _, status, damage, hp, xp = REPLY.unpack(packet)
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
