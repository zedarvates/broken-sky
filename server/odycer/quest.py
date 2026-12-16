"""Interaction intents for the optional Broken Sky welcome quest."""
import math
import struct

from .world import ProtocolError

REQUEST = struct.Struct("!BIIB")
REPLY = struct.Struct("!BBBIIffIQQII")
ACTIONS = {"journal": 0, "accept": 1, "talk": 2}
RESULTS = ("ok", "stale", "wrong_stage", "out_of_range", "unavailable", "not_installed")
PHASES = ("offered", "active", "completed", "failed")


def interact(world, sequence, action):
    if (not world.runtime or type(sequence) is not int or not 1 <= sequence <= 0x7fffffff
            or not isinstance(action, str) or action not in ACTIONS):
        raise ValueError("Invalid quest intent")
    world.send(70, REQUEST.pack(1, world.nonce, sequence, ACTIONS[action]))
    packet = world.receive(71, 10)
    if len(packet) != REPLY.size:
        raise ProtocolError("Invalid interaction response")
    version, result, phase, nonce, seq, x, z, level, xp, silver, badges, loaves = REPLY.unpack(packet)
    if ((version, nonce, seq) != (1, world.nonce, sequence) or result >= len(RESULTS)
            or phase >= len(PHASES) or not math.isfinite(x) or not math.isfinite(z)):
        raise ProtocolError("Invalid interaction response")
    response = {"sequence": seq, "result": RESULTS[result]}
    if result in (1, 5):
        return response
    response.update(phase=PHASES[phase], level=level, xp=str(xp), silver=str(silver),
                    badges=badges, loaves=loaves)
    if phase < 2:
        response.update(target=["Hegga", "Maera"][phase], point=[x, z])
    return response
