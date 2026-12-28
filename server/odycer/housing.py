"""Sky 512/4 transport for the personal portal and owner-only floor grid."""
import json
import math
import struct

from .world import ProtocolError, WEST_FIELD

VERBS = frozenset("door enter claim leave north south east west".split())
EDIT = frozenset(("place", "move", "store"))
PLAN_ARGS = {
    "build": ((1, 0xffffffff), (1, 3)),
    "help": ((1, 0xffffffff),),
    "room": ((0, 3),),
    "land": ((1, 0xffffffff), (0, 2)),
    "plan": (),
}
VISIT_ID = frozenset(("invite", "cancel", "direct", "gate", "decline", "page"))
VISIT_RESPONSES = {
    "guests": {"guests"}, "invite": {"guests"}, "cancel": {"guests"}, "page": {"guests"},
    "inbox": {"invitation", "empty"}, "decline": {"empty", "expired"},
    "direct": {"inside", "expired", "door_only", "full", "unsafe"},
    "gate": {"inside", "expired", "too_far", "full", "unsafe"},
}


def _id(n):
    return type(n) is int and 1 <= n < 2**53


def _name(value):
    return (isinstance(value, str) and 1 <= len(value.encode("utf-8")) <= 32
            and all(ord(c) >= 32 and ord(c) != 127 for c in value))


def _valid_action(action):
    if action in VERBS or action in ("decor", "inbox", "guests"):
        return True
    fields = action.split(" ")
    if fields[0] in VISIT_ID:
        return len(fields) == 2 and _id(int(fields[1])) and str(int(fields[1])) == fields[1]
    if fields[0] in PLAN_ARGS:
        limits = PLAN_ARGS[fields[0]]
    elif fields[0] in EDIT:
        limits = ((0, 0xffffffff), (1, 100))
        if fields[0] != "store":
            limits += ((-10, 10), (-7, 7), (0, 3))
        if len(fields) == len(limits) + 2:
            limits += ((1, 3),)
    else:
        return False
    if len(fields) != len(limits) + 1:
        return False
    for word, (lo, hi) in zip(fields[1:], limits):
        n = int(word)
        if str(n) != word or not lo <= n <= hi:
            return False
    return True


def _decor(doc):
    base = {"status", "result", "limit", "revision", "items"}
    if (set(doc) not in (base, base | {"area", "elsewhere"})
            or doc["result"] not in ("ok", "stale", "blocked", "state", "limit")
            or type(doc["limit"]) is not int or not 1 <= doc["limit"] <= 100
            or type(doc["revision"]) is not int or not 0 <= doc["revision"] <= 0xffffffff
            or not isinstance(doc["items"], list) or len(doc["items"]) > 100):
        raise ValueError
    seen = set()
    if "area" in doc:
        if (type(doc["area"]) is not int or not 0 <= doc["area"] <= 3
                or not isinstance(doc["elsewhere"], list) or len(doc["elsewhere"]) > 100):
            raise ValueError
        for item in doc["elsewhere"]:
            if type(item) is not int or not 1 <= item <= 100 or item in seen:
                raise ValueError
            seen.add(item)
    for row in doc["items"]:
        if not isinstance(row, list) or len(row) != 4 or any(type(n) is not int for n in row):
            raise ValueError
        item, x, y, turn = row
        if item in seen or not 1 <= item <= 100 or abs(x) > 10 or abs(y) > 7 or not 0 <= turn <= 3:
            raise ValueError
        seen.add(item)


def _plan(doc):
    ranges = {"revision": (1, 0xffffffff), "level": (1, 3), "mask": (1, 15),
              "theme": (0, 2), "job": (0, 3), "seconds": (0, 604800), "duration": (0, 604800)}
    flags = {"extensions", "garden", "offline", "helper", "owner_present"}
    if (set(doc) != {"status", "result"} | set(ranges) | flags
            or doc["result"] not in ("ok", "started", "completed", "helped", "changed",
                                     "disabled", "busy", "locked", "already", "stale", "unavailable")
            or any(type(doc[k]) is not bool for k in flags)
            or any(type(doc[k]) is not int or not lo <= doc[k] <= hi for k, (lo, hi) in ranges.items())):
        raise ValueError
    mask, job = doc["mask"], doc["job"]
    if (not mask & 1 or doc["level"] != 1 + (mask & 6).bit_count()
            or (doc["theme"] and not mask & 8) or (job and mask & (1 << job))
            or bool(job) != bool(doc["seconds"])
            or (doc["helper"] and (not job or not (doc["owner_present"] or doc["offline"])))):
        raise ValueError


def _guests(doc):
    if (set(doc) != {"status", "limit", "result", "rows", "next"}
            or type(doc["next"]) is not int or not 0 <= doc["next"] < 2**53
            or doc["result"] not in ("ok", "sent", "removed", "closed", "full", "unavailable")
            or type(doc["limit"]) is not int or not 0 <= doc["limit"] <= 8
            or not isinstance(doc["rows"], list) or len(doc["rows"]) > 80):
        raise ValueError
    seen = set()
    for row in doc["rows"]:
        if (not isinstance(row, dict) or set(row) != {"state", "id", "name"}
                or not _id(row["id"]) or not _name(row["name"])
                or row["state"] not in ("available", "pending", "inside")):
            raise ValueError
        key = (row["state"] == "available", row["id"])
        if key in seen:
            raise ValueError
        seen.add(key)


def _position(doc):
    return (type(doc["east"]) is int and abs(doc["east"]) <= 256
            and type(doc["south"]) is int and abs(doc["south"]) <= 160)


def _decode(raw):
    doc = json.loads(raw)
    if not isinstance(doc, dict):
        raise ValueError
    status = doc.get("status")
    if status == "decor":
        _decor(doc)
    elif status == "plan":
        _plan(doc)
    elif status == "guests":
        _guests(doc)
    elif status == "invitation":
        if (set(doc) != {"status", "id", "name", "seconds", "direct"}
                or not _id(doc["id"]) or not _name(doc["name"]) or type(doc["direct"]) is not bool
                or type(doc["seconds"]) is not int or not 0 <= doc["seconds"] <= 600):
            raise ValueError
    elif status == "inside":
        base = {"status", "east", "south"}
        shared = base | {"guest", "revision", "peers"}
        if set(doc) not in (base, shared, shared | {"area", "theme", "plan_revision", "owner_present"}) or not _position(doc):
            raise ValueError
        if "area" in doc and (type(doc["owner_present"]) is not bool
                              or type(doc["area"]) is not int or not 0 <= doc["area"] <= 3
                              or type(doc["theme"]) is not int or not 0 <= doc["theme"] <= 2
                              or type(doc["plan_revision"]) is not int or not 1 <= doc["plan_revision"] <= 0xffffffff):
            raise ValueError
        if "guest" in doc:
            if (type(doc["guest"]) is not bool or type(doc["revision"]) is not int
                    or not 0 <= doc["revision"] <= 0xffffffff
                    or not isinstance(doc["peers"], list) or len(doc["peers"]) > 8):
                raise ValueError
            seen = set()
            for peer in doc["peers"]:
                if (not isinstance(peer, dict) or set(peer) != {"slot", "east", "south"}
                        or type(peer["slot"]) is not int or not 0 <= peer["slot"] <= 8
                        or peer["slot"] in seen or not _position(peer)):
                    raise ValueError
                seen.add(peer["slot"])
    elif status == "door":
        if set(doc) != {"status", "x", "y", "z"}:
            raise ValueError
        for field in ("x", "y", "z"):
            n = doc[field]
            if type(n) not in (int, float) or abs(n) > 10 or not math.isfinite(n):
                raise ValueError
    elif status not in ("outside", "disabled", "unowned", "too_far", "empty", "expired",
                        "full", "unsafe", "door_only") or set(doc) != {"status"}:
        raise ValueError
    return doc


def command(world, body):
    verb = body.get("action")
    if (not world.runtime or not world.nonce or world.zone != WEST_FIELD
            or not isinstance(verb, str) or len(verb) > 56 or not verb.startswith("housing.")
            or not _valid_action(verb[8:])
            or set(body) - {"ask", "session", "action"}):
        raise ValueError
    header = struct.pack("!BBI", 1, 4, world.nonce)
    world.send(512, header + verb.encode("ascii"))
    reply = world.receive(512)
    action = verb[8:].split(" ", 1)[0]
    bound = 24576 if action in ("invite", "cancel", "guests", "page") else 4096
    if not 6 <= len(reply) <= bound + 6 or reply[0] != 1 or reply[2:6] != header[2:] or reply[1] > 1:
        raise ProtocolError("Invalid housing response")
    if reply[1]:
        raise ValueError("Housing refused")
    try:
        doc = _decode(reply[6:])
        expected = VISIT_RESPONSES.get(action, {"door", "inside", "unowned", "too_far"} if action in VERBS else {"decor"})
        if action in PLAN_ARGS:
            expected = {"plan", "inside"} if action == "room" else {"plan"}
            if doc["status"] == "inside" and doc.get("area") != int(verb.split(" ")[1]):
                raise ValueError
        if doc["status"] not in expected | {"outside", "disabled"}:
            raise ValueError
        if action in ("direct", "gate") and doc["status"] == "inside" and doc.get("guest") is not True:
            raise ValueError
        return doc
    except (ValueError, TypeError, RecursionError) as error:
        raise ProtocolError("Invalid housing document") from error
