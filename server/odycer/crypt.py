"""Private Dawn Crypt transport. No local damage, loot or victory decisions."""
import math
import struct

from .world import ProtocolError, WEST_FIELD

ROW = struct.Struct("!QBffIIf")


def snapshot(world):
    request = struct.pack("!BQ", 0xe6, world.runtime)
    world.send(50, request)
    data = world.receive(51)
    if len(data) < 26 or data[:9] != request:
        raise ProtocolError("Invalid crypt owner")
    source, instance, count = struct.unpack_from("!QQB", data, 9)
    if count > 16 or len(data) != 26 + count * ROW.size or (count and not instance):
        raise ProtocolError("Invalid crypt frame")
    rows = {}
    for uid, kind, x, z, hp, maximum, y in ROW.iter_unpack(data[26:]):
        if (not uid or uid in rows or kind > 2 or not maximum or hp > maximum
                or not math.isfinite(y) or not math.isfinite(x) or not math.isfinite(z)):
            raise ProtocolError("Invalid crypt entity")
        rows[uid] = dict(actor=str(uid), kind=kind, x=x, y=y, z=z, hp=hp, maximum=maximum)
    return source, instance, rows


def command(world, body):
    # Explicit copy binding selects the two-room protocol. Legacy clients
    # keep the original E6 transport, including the private capture fixture.
    if "copy" in body:
        from . import dawn
        return dawn.command(world, body)
    action = body.get("action")
    if (world.zone != WEST_FIELD or not world.runtime or action not in ("enter", "move", "attack", "poll", "leave")
            or set(body) - {"ask", "session", "action", "sequence", "target", "direction"}):
        raise ValueError
    if ("target" in body) != (action == "attack"):
        raise ValueError
    if ("direction" in body) != (action == "move"):
        raise ValueError
    source, instance, actors = snapshot(world)
    if not source:
        raise ProtocolError("Missing crypt source")
    if action == "enter" and not instance:
        if len(world.party()["members"]) != 4:
            return dict(status="party")
        world.crypt_reward = None
        world.send(284, struct.pack("!QQ", world.character, source))
        status, copy_id = struct.unpack("!BQ", world.receive(285))
        if status != 1:
            return dict(status="denied")
        source, instance, actors = snapshot(world)
        if not instance or instance != copy_id:
            raise ProtocolError("Crypt admission mismatch")
    elif action == "leave" and instance:
        world.send(286, struct.pack("!Q", world.character))
        response = world.receive(287)
        if not response or response[0] != 1:
            return dict(status="denied")
        source, instance, actors = snapshot(world)
        if instance:
            raise ProtocolError("Crypt exit mismatch")
    elif action == "move" and instance and world.runtime in actors:
        unit = actors[world.runtime]
        step = body["direction"]
        if type(step) is not int or step not in range(4):
            raise ValueError
        dx, dz = ((1, 0), (-1, 0), (0, 1), (0, -1))[step]
        world.send(30, struct.pack("!fff", unit["x"] + dx * .28, unit["y"], unit["z"] + dz * .28))
    elif action == "attack" and instance:
        target = next((uid for uid, row in actors.items() if row["kind"] and row["actor"] == body["target"]), None)
        if target and not world.crypt_reward:
            world.send(40, struct.pack("!QI", target, 0))
    reply = dict(status="inside" if instance else "outside", instance=str(instance), actors=list(actors.values()))
    if instance and world.crypt_reward and world.crypt_reward[0] == instance:
        _, gold, xp = world.crypt_reward
        reply.update(status="cleared", gold=gold, xp=xp)
    return reply
