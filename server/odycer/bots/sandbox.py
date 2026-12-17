"""Disposable HTTP world for integration tests. No accounts or external services."""
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, HTTPServer
import json
import math
import secrets
from threading import Thread

from ..gateway import Link
from ..quest import REQUEST, REPLY
from . import uo


class World:
    zone = None
    runtime = generation = 0

    def __init__(self, arena, uid, name):
        self.arena, self.uid, self.name = arena, uid, name
        self.npcs, self.creatures = [], []
        self.nonce = secrets.randbits(32)
        self.position = (0., 0., 0.)
        self.phase = 0
        self.turn_ins = 0
        self.reward = tuple(map(int, uo.welcome_reward()))

    @property
    def players(self):
        return {w.runtime: w.position for w in self.arena.worlds if w.runtime}

    def list_characters(self):
        return {self.uid: {"name": self.name}}

    def enter(self, uid):
        if uid != self.uid:
            raise ValueError
        self.runtime = uid

    def move(self, dx, dz):
        if any(type(n) is not int or abs(n) > 1 for n in (dx, dz)):
            raise ValueError
        self.generation += 1
        x, _, z = self.position
        self.position = (x + .4 * dx, 0., z + .4 * dz)
        return 0

    def send(self, opcode, data):
        version, nonce, seq, action = REQUEST.unpack(data)
        if (opcode, version, nonce) != (70, 1, self.nonce):
            raise ValueError
        self.seq, self.action = seq, action

    def receive(self, opcode, timeout):
        # Both UE probes must see their peer head west before heading east.
        points = [(-5., 0.), (12., -6.), (0., 0.)]
        x, _, z = self.position
        result = 0
        if self.action:
            if self.action != self.phase + 1:
                result = 2
            elif math.dist((x, z), points[self.phase]) > 3:
                result = 3
            else:
                self.phase += 1
                self.turn_ins += int(self.phase == 2)
        n = self.turn_ins
        return REPLY.pack(1, result, self.phase, self.nonce, self.seq,
                          *points[self.phase], 1, *(value*n for value in self.reward))


class Arena:
    def __init__(self, config):
        self.worlds = [World(self, i, config[k]) for i, k in
                       enumerate(("guardian", "scout"), 1)]
        self.links = {}

    def connect(self, world):
        if any(link.world is world for link in self.links.values()):
            raise RuntimeError("Already connected")
        key = secrets.token_urlsafe(32)
        self.links[key] = Link(world)
        return key

    def dispatch(self, path, body):
        key = body["session"]
        link = self.links[key]
        if path == "/uo/logout":
            link.world.runtime = 0
            del self.links[key]
            return {}
        if path not in ("/uo/heroes", "/uo/enter", "/uo/input", "/uo/quest"):
            raise ValueError
        return link.dispatch(path[3:], body)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        try:
            size = int(self.headers["Content-Length"])
            if not 0 < size <= 4096:
                raise ValueError
            body = json.loads(self.rfile.read(size))
            ask = body["ask"]
            data = self.server.arena.dispatch(self.path, body)
            response = dict(data, ask=ask, ok=True)
        except (ValueError, KeyError, TypeError, OSError):
            response = dict(ok=False, why="bad_request")
        raw = json.dumps(response).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)


class Listener(HTTPServer):
    def get_request(self):
        stream, address = super().get_request()
        stream.settimeout(3)
        return stream, address


@contextmanager
def serve(config):
    with Listener(("127.0.0.1", 0), Handler) as server:
        server.arena = arena = Arena(config)
        arena.port = server.server_port
        worker = Thread(target=server.serve_forever, args=(.05,), daemon=True)
        worker.start()
        try:
            yield arena
        finally:
            server.shutdown()
            worker.join()


def run(config):
    with serve(config) as arena:
        def login(index):
            account = uo.LocalAccount(arena.port)
            account.session = arena.connect(arena.worlds[index])
            return account

        report = uo.exercise(config, login, pause=lambda seconds: None)
        if arena.links or [w.turn_ins for w in arena.worlds] != [1, 1]:
            raise RuntimeError("Session or reward invariant failed")
        report["mode"] = "loopback-fixture"
        return report
