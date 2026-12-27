"""One local Caldeira board per admitted Odycer link. No simulated realm."""
import hmac
import json
import secrets
import struct
import time
from functools import lru_cache

import caldera
import export_zig
from server.odycer.world import ProtocolError, WEST_FIELD

REQUEST = struct.Struct("!BIIQQBBB")
HEADER = struct.Struct("!BBIQBBQIIIIIII")
MEMBER = struct.Struct("!QH")
ERRORS = ("", "Caldeira disabled", "Stale action", "Plan mismatch", "Group up first",
          "Gather at Dawnglade", "Level too low", "Leader only", "Run closed",
          "Invalid move", "No free boards", "Reward storage unavailable")
STATES = ("waiting", "run", "done", "timeout")
OPS = {"poll": 0, "start": 1, "step": 2, "leave": 3, "motion": 4, "jump": 5}


@lru_cache(maxsize=1)
def layout():
    plan = json.loads(caldera.PLAN.read_bytes())
    graph, marks, _ = caldera.validate(plan)
    fingerprint = int(export_zig.generate().split("0x", 1)[1][:16], 16)
    profiles = json.loads((caldera.ROOT / 'bosses.json').read_bytes())
    maximum = [p['base_hp']+plan['min_level']*p['hp_per_level'] for p in profiles]
    return plan, graph, sorted(p for p,m in marks.items() if m == 'spawner'), fingerprint, maximum


def exchange(world, sequence, operation, run, to=None):
    if (world.zone != WEST_FIELD or not world.runtime or not world.nonce or
            type(sequence) is not int or not 1 <= sequence <= 0xffffffff or
            type(run) is not int or not 0 <= run < 2**64 or operation not in OPS):
        raise ValueError("Invalid intent")
    if operation == "step":
        if (type(to) is not list or len(to) != 2 or
                any(type(x) is not int or not 0 <= x < 48 for x in to)):
            raise ValueError("Invalid cell")
    elif operation == "motion":
        if (type(to) is not list or len(to)!=2 or
                any(type(x) is not int or not -127<=x<=127 for x in to)):
            raise ValueError("Invalid displacement")
        to=[x & 255 for x in to]
    elif to is not None:
        raise ValueError("Unexpected cell")
    plan, graph, seals, fingerprint, maximum = layout()
    request = REQUEST.pack(0xc7, world.nonce, sequence, fingerprint, run, OPS[operation], *(to or (0,0)))
    world.send(40, request)
    response = world.receive(44, 10)
    if len(response) != len(request)+128 or not response.startswith(request):
        raise ProtocolError("Invalid Caldeira frame")
    data = response[len(request):]
    status, phase, party, leader, count, level, number, ms, cost, elapsed, *hp = HEADER.unpack_from(data)
    if status >= len(ERRORS):
        raise ProtocolError("Invalid status")
    if status:
        return {"error": ERRORS[status]}
    if (not party or not 2 <= count <= 5 or phase >= len(STATES) or
            bool(number) != bool(phase) or not 1 <= level <= plan['min_level']):
        raise ProtocolError("Invalid run")
    positions = {}
    heights = {}
    for i in range(count):
        actor, cell = MEMBER.unpack_from(data, HEADER.size + i*MEMBER.size)
        heights[actor]=(cell>>12)*8
        cell &= 4095
        pos = (cell%48, cell//48)
        if not actor or actor in positions or pos not in graph:
            raise ProtocolError("Invalid member")
        positions[actor] = pos
    if leader not in positions or world.runtime not in positions:
        raise ProtocolError("Invalid party")
    # Keep entity IDs opaque in the browser. Order comes from the party snapshot.
    names = {actor: f'P{i+1}' for i,actor in enumerate(positions)}
    result = dict(zig=True, group=str(party), board=str(number), name=names[world.runtime],
                  leader=world.runtime == leader, team=list(names.values()), state=STATES[phase],
                  cap=5, plan=plan, version=1, scores=[], minEntry=level)
    if data[102]:
        if data[102] != 1 or data[103] > 1 or phase not in (0, 2) or (data[103] and not phase):
            raise ProtocolError("Invalid reward")
        result.update(shards=int.from_bytes(data[104:108],"big"), earned=bool(data[103]))
    if phase:
        if any(value > cap for value,cap in zip(hp,maximum)):
            raise ProtocolError("Invalid boss health")
        coords = {}
        for i,(actor,cell) in enumerate(positions.items()):
            xy=struct.unpack_from("!HH",data,108+4*i)
            if tuple((a+50)//100 for a in xy)!=cell:
                raise ProtocolError("Invalid precise position")
            coords[names[actor]]=xy
        result.update(heights={names[k]:v for k,v in heights.items()},coords=coords,pos={names[k]:v for k,v in positions.items()}, hp=hp, maxHp=maximum,
                      lit=[p for p,h in zip(seals,hp) if h==0], boss=hp[-1]==0,
                      penalty=cost/1000, remaining=ms//1000, elapsed=elapsed/1000)
    return result


class Board:
    """Issue a random, board-only capability. Never send a gateway session to CEF."""
    def __init__(self, gateway, session):
        self.gateway = gateway
        self.session = session
        self.key = secrets.token_hex(32)
        with gateway.lock:
            self.link = gateway.links[session]
        self.actor = None
        self.last_view = None

    def call(self, body):
        if not isinstance(body, dict) or type(body.get("key")) is not str or not hmac.compare_digest(
                body["key"], self.key):
            raise ValueError("Access denied")
        op = body.get("op")
        if type(op) is not str or op not in OPS:
            raise ValueError("Unsupported operation")
        fields = {"op","key","board"} | ({"to"} if op in ("step","motion") else set())
        if set(body) != fields:
            raise ValueError("Invalid fields")
        run = body["board"]
        if not isinstance(run, str) or not run.isascii() or not run.isdecimal() or len(run)>20:
            raise ValueError("Invalid run")
        link = self.link
        with link.lock:
            with self.gateway.lock:
                if self.gateway.links.get(self.session) is not link:
                    raise ValueError("Session closed")
            world = link.world
            if (not world.runtime or time.monotonic()-link.last > 60 or
                    self.actor not in (None, (world.runtime, world.nonce))):
                raise ValueError("Session closed")
            self.actor = (world.runtime, world.nonce)
            def request(action, vector):
                link.caldeira_sequence = getattr(link, "caldeira_sequence", 0)+1
                view=exchange(world, link.caldeira_sequence, action, int(run), vector)
                if "error" not in view:
                    self.last_view=view
                return view
            if op=="step" and self.last_view and self.last_view.get("state")=="run":
                # Keep the optional map view on the same speed and collision budget.
                dest=body["to"]
                if not isinstance(dest,list) or len(dest)!=2 or any(type(v)!=int for v in dest):
                    raise ValueError("Invalid cell")
                pos=self.last_view["coords"][self.last_view["name"]]
                delta=[100*v-a for v,a in zip(dest,pos)]
                if sum(d*d for d in delta)!=10000 or all(delta):
                    raise ValueError("Invalid step")
                half=[d//2 for d in delta]
                view=request("motion",half)
                if view.get("state")!="run":return view
                time.sleep(.105)
                return request("motion",half)
            return request(op, body.get("to"))


@lru_cache(maxsize=1)
def native_edges():
    """Direction bits are identical to the validated Zig export."""
    graph = layout()[1]
    return "".join(format(sum(1 << i for i, p in enumerate(
        ((x+1,z),(x-1,z),(x,z+1),(x,z-1))) if p in graph.get((x,z), ())), "x")
        for z in range(48) for x in range(48))


class Handler(caldera.Handler):
    def do_GET(self):
        if self.path == '/bosses':
            return self.send_error(404)
        super().do_GET()

    def do_POST(self):
        if (self.path != '/api' or self.headers.get("Host") != self.authority or
                self.headers.get("Origin") != "http://"+self.authority or
                self.headers.get("Content-Type") != "application/json"):
            return self.send_error(403)
        try:
            n = int(self.headers.get("Content-Length", "0"))
            if not 0 < n <= 512:
                raise ValueError
            result = self.server.board.call(json.loads(self.rfile.read(n)))
        except (ValueError, KeyError, TypeError, OSError, ProtocolError):
            result = {"error":"Caldeira unavailable"}
        if self.headers.get("X-Caldeira-View") == "3d" and "plan" in result:
            del result["plan"]
            if result["state"] != "waiting":
                result["edges"] = native_edges()
        self.send(json.dumps(result).encode(), "application/json")


def open_board(gateway, session):
    board = Board(gateway, session)
    server = caldera.WorkshopServer(("127.0.0.1", 0), Handler)
    server.board = board
    return server
