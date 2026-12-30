"""Two-room Dawn Crypt transport. All timers, damage and payouts belong to Zig."""
import struct

from .world import ProtocolError, WEST_FIELD

REQUEST = struct.Struct("!BIIQBB")
PREFIX = struct.Struct("!BQ")
STATE = struct.Struct("!BBIHHBBBHBBBBB")
HERO = struct.Struct("!QhhBBBB")
ACTIONS = ("poll", "enter", "leave", "move", "attack", "use", "revive", "cancel", "recover", "recruit", "roster", "dismiss")
TARGETS = ("watch1", "watch2", "keeper")
PHASES = ("waiting", "watch", "gate", "keeper", "shield", "frenzy", "chest", "expired")


def request(world, body):
    action = body.get("action")
    seq = body.get("sequence")
    copy = body.get("copy")
    allowed = {"ask", "session", "action", "sequence", "copy"}
    if (world.zone != WEST_FIELD or not world.runtime or not world.nonce or action not in ACTIONS
            or type(seq) is not int or not 1 <= seq <= 0x7fffffff
            or not isinstance(copy, str) or not copy.isascii() or not copy.isdecimal()
            or len(copy) > 20 or str(int(copy)) != copy or int(copy) >= 2**64
            or (copy == "0") != (action in ("enter", "recover", "recruit", "roster", "dismiss"))):
        raise ValueError("Invalid dawn intent")
    arg = 0
    if action == "move":
        allowed.add("direction")
        arg = body.get("direction")
        if type(arg) is not int or arg not in range(4):
            raise ValueError("Invalid direction")
    elif action == "attack":
        allowed.add("target")
        arg = TARGETS.index(body.get("target")) + 1
    if action == "recruit":
        allowed.add("npc")
    if set(body) - allowed:
        raise ValueError("Unexpected dawn argument")
    # The wire uses opcode 4 for the actor's equipped primary, resolved by Zig.
    if action == "recruit":
        npc = body.get("npc")
        if not isinstance(npc, str) or not npc.isascii() or not npc.isdecimal() or not 0 < len(npc) <= 20 or not 0 < int(npc) < 2**64 or str(int(npc)) != npc:
            raise ValueError("Invalid contact")
        copy = npc
    return REQUEST.pack(0xd7, world.nonce, seq, int(copy), ACTIONS.index(action), arg)


def decode(world, sent, data):
    if len(data) != REQUEST.size + PREFIX.size + STATE.size + 4 * HERO.size or not data.startswith(sent):
        raise ProtocolError("Invalid dawn reply")
    status, instance = PREFIX.unpack_from(data, REQUEST.size)
    expected = REQUEST.unpack(sent)[3]
    if sent[17] >= ACTIONS.index("recruit"):
        if status not in (3, 7, 8) or instance or any(data[REQUEST.size + PREFIX.size:]):
            raise ProtocolError("Invalid companion response")
        return {"status": {3: "denied", 7: "accompanied", 8: "unaccompanied"}[status]}
    if status in (0, 2, 3, 5, 6):
        if (status == 5 and sent[17] != ACTIONS.index("leave")) or (status == 6 and sent[17] != ACTIONS.index("recover")):
            raise ProtocolError("Unexpected dawn receipt")
        if instance or any(data[REQUEST.size + PREFIX.size:]):
            raise ProtocolError("Unexpected dawn state")
        return {"status": {0: "outside", 2: "party", 3: "denied", 5: "pending", 6: "recovered"}[status]}
    if status not in (1, 4) or not instance or (expected and instance != expected):
        raise ProtocolError("Invalid dawn instance")
    start = REQUEST.size + PREFIX.size
    (phase, ready, left, wipes, boss, first, second, lit, progress, slot,
     eligible, paid, gold, xp) = STATE.unpack_from(data, start)
    if (phase >= 7 or ready > 15 or slot >= 4 or not ready & (1 << slot)
            or left > (300000 if phase == 6 else 900000)
            or boss > 600 or first > 60 or second > 60 or lit > 3 or progress > 5000
            or bool(boss) != (phase in (3, 4, 5)) or (phase != 4 and (lit or progress))
            or paid > eligible or eligible > 1 or (paid and phase != 6)
            or gold != paid * 5 or xp > paid * 20):
        raise ProtocolError("Invalid dawn state")
    actors = []
    ids = set()
    for i, (uid, x, z, hp, channel, protection, held) in enumerate(HERO.iter_unpack(data[start + STATE.size:])):
        if (not uid or uid in ids or (i == slot and uid != world.runtime) or hp > 100 or
                abs(x) > 210 or abs(z) > 290 or channel > 6 or protection > 30 or held > 50):
            raise ProtocolError("Invalid dawn hero")
        ids.add(uid)
        if ready & (1 << i):
            actors.append(dict(actor=str(uid), kind=0, x=x / 100, z=z / 100, y=0, hp=hp,
                               maximum=100, channel=channel, protection=protection, held=held))
    for name, hp, z in zip(TARGETS, (first, second, boss), (-2.35, 2.35, 0)):
        if hp and phase != 0:
            keeper = name == "keeper"
            actors.append(dict(actor=name, hp=hp, kind=2 if keeper else 1, maximum=600 if keeper else 60,
                               x=-1.85 if keeper else -1.32, z=z, y=0))
    return dict(status="cleared" if phase == 6 else "inside", actors=actors, instance=str(instance),
                phase=PHASES[phase], ready=ready, remaining=left, wipes=wipes, lit=lit,
                progress=progress, slot=slot, eligible=eligible, paid=paid, gold=gold, xp=xp,
                blocked=int(status == 4))


def command(world, body):
    packet = request(world, body)
    world.send(40, packet)
    return decode(world, packet, world.receive(44))
