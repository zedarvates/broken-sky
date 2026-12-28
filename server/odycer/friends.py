"""West Field friend transport. No account IDs, positions or timers from HTTP."""
import json
import re
import struct

from .world import ProtocolError, WEST_FIELD


_RESULTS = {"ok", "waiting", "sent", "accepted", "declined", "expired", "changed", "combat",
            "cooldown", "blocked", "busy", "arrived", "refused"}
_ACTIVE = {"incoming_add", "incoming_visit", "friend", "nearby"}
_PASSIVE = {"offline", "adding", "visiting"}


def _decode(raw):
    doc = json.loads(raw)
    if (not isinstance(doc, dict) or set(doc) != {"result", "remaining", "rows"}
            or doc["result"] not in _RESULTS or type(doc["remaining"]) is not int
            or not 0 <= doc["remaining"] <= 86400
            or not isinstance(doc["rows"], list) or len(doc["rows"]) > 128):
        raise ValueError
    for row in doc["rows"]:
        if not isinstance(row, dict) or set(row) != {"ticket", "state", "name", "zone"}:
            raise ValueError
        state, name, ticket = row["state"], row["name"], row["ticket"]
        if (state not in _ACTIVE | _PASSIVE or type(ticket) is not int
                or not 0 <= ticket < 2**64 or bool(ticket) != (state in _ACTIVE)
                or row["zone"] != ("" if state == "offline" else "West Field")
                or not isinstance(name, str) or not name.isprintable()
                or not 1 <= len(name.encode("utf-8")) <= 32):
            raise ValueError
        row["ticket"] = str(ticket)
    return doc


def command(world, body):
    if not world.runtime or not world.nonce or world.zone != WEST_FIELD:
        raise ValueError
    verb = body.get("action")
    # 512/4 is shared. Housing never reads a contact, ticket or visit policy.
    if isinstance(verb, str) and verb.startswith("housing."):
        from .housing import command as housing_command
        return housing_command(world, body)
    fields = set(body) - {"ask", "session", "action"}
    if verb in ("poll", "peek") and not fields:
        payload = verb
    elif verb in ("add", "visit", "accept", "decline") and fields == {"ticket"}:
        ticket = body["ticket"]
        if (not isinstance(ticket, str) or not re.fullmatch("[1-9][0-9]{0,19}", ticket)
                or int(ticket) >= 2**64):
            raise ValueError
        payload = f"{verb} {ticket}"
    else:
        raise ValueError
    header = struct.pack("!BBI", 1, 4, world.nonce)
    world.send(512, header + payload.encode("ascii"))
    reply = world.receive(512)
    if not 6 <= len(reply) <= 32774 or reply[0] != 1 or reply[2:6] != header[2:]:
        raise ProtocolError("Invalid friend response")
    if reply[1]:
        raise ValueError
    try:
        return _decode(reply[6:])
    except (ValueError, TypeError, RecursionError) as error:
        raise ProtocolError("Invalid friend document") from error
