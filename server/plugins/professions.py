"""UO gateway codec. Never accept quantities, ranks or character ids from UE."""
import struct

REQUEST = struct.Struct("!BIIBI")
RESULTS = ("ok", "stale", "locked", "missing", "full", "cooling", "invalid", "distant", "depleted", "unavailable",
           "started", "busy", "early", "cancelled", "interrupted", "failed", "extra")


def workshop(world, body, west_field, protocol_error):
    seq, recipe, revision = (body.get(k) for k in ("sequence", "recipe", "revision"))
    phase = body.get("phase")
    if (not world.runtime or not world.nonce or world.zone != west_field
            or set(body) - {"ask", "session", "sequence", "recipe", "revision", "phase"}
            or type(seq) is not int or not 1 <= seq <= 0x7fffffff
            or type(recipe) is not int or not (0 <= recipe < 16 or recipe == 255)
            or type(revision) is not int or not 0 <= revision <= 0x7fffffff):
        raise ValueError("Invalid workshop intent")
    gathering = recipe in (0, 1, 2, 3, 8, 9, 10, 11)
    if gathering:
        if phase not in ("start", "finish", "cancel"):
            raise ValueError("Missing or invalid gathering phase")
        recipe += {"start": 16, "finish": 0, "cancel": 32}[phase]
    elif "phase" in body:
        raise ValueError("Only gathering has phases")
    packet = REQUEST.pack(0xe6, world.nonce, seq, recipe, revision)
    world.send(50, packet)
    ack = world.receive(51)
    if (len(ack) != 39 or not ack.startswith(packet) or ack[14] >= len(RESULTS)
            or not all(1 <= n <= 75 for n in ack[19:23]) or max(ack[23:]) > 99):
        raise protocol_error("Invalid workshop reply")
    return dict(sequence=seq, result=RESULTS[ack[14]], revision=int.from_bytes(ack[15:19],"big"),
                rank=list(ack[19:23]), stock=list(ack[23:]))
