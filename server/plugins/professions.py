"""UO gateway codec. Never accept quantities, ranks or character ids from UE."""
import struct

REQUEST = struct.Struct("!BIIBI")
RESULTS = ("ok", "stale", "locked", "missing", "full", "cooling", "invalid", "distant", "depleted", "unavailable",
           "started", "busy", "early", "cancelled", "interrupted", "failed", "extra")


def workshop(world, body, west_field, protocol_error):
    seq, recipe, revision = (body.get(k) for k in ("sequence", "recipe", "revision"))
    phase = body.get("phase")
    edition = body.get("edition", 1)
    if type(edition) is not int or edition not in (1, 2):
        raise ValueError("Invalid workshop edition")
    if (not world.runtime or not world.nonce or world.zone != west_field
            or set(body) - {"ask", "session", "sequence", "recipe", "revision", "phase", "edition"}
            or type(seq) is not int or not 1 <= seq <= 0x7fffffff
            or type(recipe) is not int or not (0 <= recipe < 16 * edition or recipe == 255)
            or type(revision) is not int or not 0 <= revision <= 0x7fffffff):
        raise ValueError("Invalid workshop intent")
    extended = 16 <= recipe < 32
    code = recipe + 48 if extended else recipe
    if recipe != 255 and recipe % 8 < 4:
        if phase not in ("start", "finish", "cancel"):
            raise ValueError("Missing or invalid gathering phase")
        code += {"start": 16, "finish": 0, "cancel": 32}[phase]
    elif phase == "eat" and 29 <= recipe <= 31:
        code = 112 + recipe - 29
    elif "phase" in body:
        raise ValueError("Invalid workshop phase")

    def exchange(wire, second):
        packet = REQUEST.pack(0xe6, world.nonce, seq, wire, revision)
        world.send(50, packet)
        ack = world.receive(51)
        if len(ack) != 39 or not ack.startswith(packet) or ack[14] >= len(RESULTS):
            raise protocol_error("Invalid workshop reply")
        ranks = list(ack[19:23])
        charges = 0
        if second:
            charges = (ranks[0] >> 7) | ((ranks[1] >> 7) << 1)
            ranks[0] &= 127
            ranks[1] &= 127
        if not all(1 <= n <= 75 for n in ranks) or max(ack[23:]) > 99:
            raise protocol_error("Invalid workshop quantities")
        return dict(sequence=seq, result=RESULTS[ack[14]], revision=int.from_bytes(ack[15:19], "big"),
                    rank=ranks, stock=list(ack[23:])), charges

    reply, charges = exchange(code, extended)
    if edition == 1:
        return reply
    # The gateway holds the session lock. Never retry a mutation to reconcile pages.
    other, extra = exchange(255 if extended else 254, not extended)
    if other["result"] != "ok" or other["revision"] != reply["revision"]:
        raise protocol_error("Inconsistent workshop pages")
    first, second = (other, reply) if extended else (reply, other)
    return dict(reply, rank=first["rank"] + second["rank"], stock=first["stock"] + second["stock"],
                charges=charges if extended else extra)
