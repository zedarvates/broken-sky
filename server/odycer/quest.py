"""Interaction intents for the optional Broken Sky welcome quest."""
import math
import re
import struct

from .world import ProtocolError

REQUEST = struct.Struct("!BIIB")
REPLY = struct.Struct("!BBBIIffIQQII")
ACTIONS = {"journal": 0, "accept": 1, "talk": 2}
RESULTS = ("ok", "stale", "wrong_stage", "out_of_range", "unavailable", "not_installed", "wrong_contact")
PHASES = ("offered", "active", "completed", "failed")
FIELD_PHASES = {4: "active", 5: "completed"}


def interact(world, sequence, action, npc=None):
    if (not world.runtime or type(sequence) is not int or not 1 <= sequence <= 0x7fffffff
            or not isinstance(action, str) or action not in ACTIONS):
        raise ValueError("Invalid quest intent")
    targeted = world.zone is not None and action != "journal"
    if targeted:
        if (not isinstance(npc, str) or not re.fullmatch("[1-9][0-9]{0,19}", npc)
                or int(npc) >= 2**64):
            raise ValueError("Expected NPC instance")
    elif npc is not None:
        raise ValueError("Unexpected NPC instance")
    request = REQUEST.pack(2 if targeted else 1, world.nonce, sequence, ACTIONS[action])
    world.send(70, request + (struct.pack("!Q", int(npc)) if targeted else b""))
    packet = world.receive(71, 10)
    terrain = world.zone is not None
    if len(packet) != REPLY.size + (4 if terrain else 0):
        raise ProtocolError("Invalid interaction response")
    version, result, phase, nonce, seq, x, z, level, xp, silver, badges, loaves = REPLY.unpack_from(packet)
    field = FIELD_PHASES.get(phase)
    if ((version, nonce, seq) != (2 if terrain else 1, world.nonce, sequence) or result >= len(RESULTS)
            or (phase >= len(PHASES) and not (terrain and result == 0 and field))
            or not math.isfinite(x) or not math.isfinite(z)):
        raise ProtocolError("Invalid interaction response")
    height = struct.unpack_from("!f", packet, REPLY.size)[0] if terrain else 0.0
    if not math.isfinite(height):
        raise ProtocolError("Invalid contact elevation")
    response = {"sequence": seq, "result": RESULTS[result]}
    if result in (1, 5):
        return response
    # Keep the welcome flag for existing vendors, probes and inventory gates.
    response.update(phase="completed" if field else PHASES[phase], level=level, xp=str(xp), silver=str(silver),
                    badges=badges, loaves=loaves)
    if field:
        response["first_victory"] = field
        if field == "active":
            response.update(target="Driftstone", point=[x, z], height=height)
    elif phase < 2:
        if terrain:
            response["height"] = height
        response.update(target=["Hegga", "Maera"][phase], point=[x, z])
    return response
