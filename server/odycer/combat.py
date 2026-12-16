"""Transport a Knight's Hew intent to the selected UO session."""
import re
import struct

from .world import ProtocolError, WEST_FIELD

REQUEST = struct.Struct("!BIIQ")
REPLY = struct.Struct("!BIIQBIIQ")
RESULTS = ("ok", "stale", "invalid_target", "unavailable", "out_of_range",
           "obstructed", "cooldown", "defeated")


def hew(world, sequence, target):
    if (not world.runtime or world.zone != WEST_FIELD
            or type(sequence) is not int or not 1 <= sequence <= 0x7fffffff
            or not isinstance(target, str) or not re.fullmatch("[1-9][0-9]{0,19}", target)
            or int(target) >= 2**64):
        raise ValueError("Invalid combat intent")
    request = REQUEST.pack(1, world.nonce, sequence, int(target))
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
