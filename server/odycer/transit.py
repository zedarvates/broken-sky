"""West Field movement layout 6. Bind the destination to the current NPC."""
import struct

from .world import ProtocolError

TRAILER = struct.Struct("!6BH2B2HQ")


def intent(layout, destination, dx, dz, boarding=0):
    if any(type(n) is not int or not 0 <= n <= 3 for n in (destination, boarding)):
        raise ValueError("Invalid post")
    if bool(destination) != bool(boarding) or destination and (layout != 6 or dx or dz or boarding == destination):
        raise ValueError("Board from rest in West Field")
    return bytes([destination, boarding]) if layout == 6 else b""


def split(packet):
    if len(packet) < TRAILER.size:
        raise ProtocolError("Missing transit state")
    head, tail = packet[:-TRAILER.size], packet[-TRAILER.size:]
    result, post, known, origin, target, kind, left, air, road, flight_ms, ride_ms, silver = TRAILER.unpack(tail)
    if (result > 7 or post > 3 or known > 7 or kind > 2
            or not min(air, road, flight_ms, ride_ms) or flight_ms + ride_ms > 65535):
        raise ProtocolError("Invalid transit state")
    if result == 1:
        if post or not (1 <= origin <= 3 and 1 <= target <= 3) or origin == target or not kind:
            raise ProtocolError("Invalid journey")
        lo, hi = sorted((origin, target))
        if any(not known & (1 << (i-1)) for i in range(lo, hi+1)):
            raise ProtocolError("Unknown connection")
        duration = (flight_ms if lo == 1 else 0) + (ride_ms if hi == 3 else 0)
        if not 0 < left <= duration or (kind == 1 and lo != 1) or (kind == 2 and hi != 3):
            raise ProtocolError("Invalid journey time or mount")
    elif origin or target or kind or left:
        raise ProtocolError("Unexpected journey")
    return head, dict(result=result, post=post, known=known, origin=origin, target=target,
                      kind=kind, left=left, air=air, road=road, flight_ms=flight_ms, ride_ms=ride_ms,
                      silver=str(silver))
