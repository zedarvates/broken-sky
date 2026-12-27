import sys
import threading
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import zig_panel as panel
import export_zig
import zig_client


class Protocol(unittest.TestCase):
    def setUp(self):
        self.world = SimpleNamespace(zone=panel.WEST_FIELD, runtime=17, nonce=4, send=Mock())
        self.link = SimpleNamespace(world=self.world, lock=threading.Lock(), last=time.monotonic())
        self.gw = SimpleNamespace(lock=threading.Lock(), links={"client":self.link})
        self.board = panel.Board(self.gw, "client")
        self.request = dict(op="poll", key=self.board.key, board="0")

    def packet(self, actors=(17,30), phase=1):
        data = bytearray(128)
        panel.HEADER.pack_into(data,0,0,phase,8,17,len(actors),5,7,885000,1500,0,0,45,270,500)
        for i,actor in enumerate(actors):
            panel.struct.pack_into("!HH",data,108+4*i,(23+i)*100,4400)
            panel.MEMBER.pack_into(data,52+10*i,actor,2135+i)
        return self.world.send.call_args.args[1] + bytes(data)

    def test_sent_inputs_and_mirror(self):
        self.world.receive = lambda op,deadline:self.packet()
        result = self.board.call(self.request)
        self.assertEqual(self.world.send.call_args.args[0],40)
        packet = panel.REQUEST.unpack(self.world.send.call_args.args[1])
        self.assertEqual(packet,(0xc7,4,1,panel.layout()[3],0,0,0,0))
        self.assertEqual(result["pos"],{"P1":(23,44),"P2":(24,44)})
        self.assertTrue(result["leader"])
        self.assertEqual(result["lit"],[(4,10)])
        self.assertNotIn(self.board.key, str(result))
        self.assertNotIn('client',str(result))

    def test_scope_and_fields(self):
        for fields in ({"key":"wrong"}, {"op":"unlock"}, {"actor":42}, {"role":"admin"},
                       {"hp":0}, {"op":"step","to":[True,12]}, {"op":"step","to":[48,23]},
                       {"board":"-1"}, {"board":1}, {"to":[19,23]}, {"op":"step"}):
            with self.assertRaises(ValueError):
                self.board.call({**self.request,**fields})
        self.world.send.assert_not_called()

    def test_disconnected_replaced_and_expired(self):
        self.link.last -= 61
        with self.assertRaises(ValueError):
            self.board.call(self.request)
        self.link.last = time.monotonic()
        self.world.receive = lambda op,deadline:self.packet()
        self.board.call(self.request)
        self.world.nonce += 1
        with self.assertRaises(ValueError):
            self.board.call(self.request)
        self.gw.links.clear()
        with self.assertRaises(ValueError):
            self.board.call(self.request)
        self.assertEqual(self.world.send.call_count,1)

    def test_packet_binding(self):
        for reply in (lambda:self.packet()[:-1], lambda:b'x'+self.packet()[1:],
                      lambda:self.packet((17,17)), lambda:self.packet((19,30)),lambda:self.packet(phase=9)):
            self.world.receive = lambda op,deadline:reply()
            with self.assertRaises(panel.ProtocolError):
                self.board.call(self.request)

    def test_compiled_plan(self):
        content = export_zig.generate()
        self.assertEqual(content,export_zig.generate())
        self.assertEqual(len(panel.layout()[1]),836)
        self.assertEqual(panel.layout()[-1],[170,225,270,500])
        self.assertIn("pub const seconds = 900;",content)
        self.assertIn("pub const level = 5;",content)
        self.assertEqual(panel.HEADER.size,52)
        self.assertEqual(panel.REQUEST.size,28)

    def test_native_listener_bound_to_one_session(self):
        self.gw.call = Mock(return_value={"heroes":[]})
        with zig_client.serving(zig_client.native_listener(self.gw, "client")) as native:
            player = zig_client.LocalAccount(native.server_port)
            player.session = "other"
            with self.assertRaises(OSError):
                player.call("heroes")
            self.gw.call.assert_not_called()
            player.session = "client"
            self.assertEqual(player.call("heroes")["heroes"], [])
            with self.assertRaises(OSError):
                player.call("create", name="unexpected")
            self.gw.call.assert_called_once()

    def test_embedded_http_origin_and_binding(self):
        import http.client
        import json
        self.world.receive = lambda op,deadline:self.packet()
        with zig_client.serving(panel.open_board(self.gw, "client")) as server:
            def poll(origin, key):
                conn = http.client.HTTPConnection('127.0.0.1', server.server_port, timeout=5)
                try:
                    conn.request('POST','/api', json.dumps(dict(self.request,key=key)),
                                 {'Content-Type':'application/json','Origin':origin})
                    reply = conn.getresponse()
                    return reply.status, reply.read()
                finally:
                    conn.close()
            trusted = f'http://127.0.0.1:{server.server_port}'
            self.assertEqual(poll("http://example.invalid",server.board.key)[0],403)
            self.assertIn("error",json.loads(poll(trusted,"wrong")[1]))
            self.world.send.assert_not_called()
            self.assertEqual(json.loads(poll(trusted,server.board.key)[1])['hp'][-1],500)

    def test_native_edges_and_persistent_reward(self):
        edges=panel.native_edges()
        self.assertEqual(len(edges),2304)
        self.assertEqual(sum(c!='0' for c in edges),836)
        self.assertTrue(int(edges[2135],16)&8)
        def final(*args):
            data=bytearray(self.packet(phase=2))
            data[-26:-20]=bytes([1,1,0,0,0,7])
            return bytes(data)
        self.world.receive=final
        view=self.board.call(self.request)
        self.assertEqual((view['earned'],view['shards']),(True,7))
        def malformed(*args):
            data=bytearray(final())
            data[-25]=2
            return bytes(data)
        self.world.receive=malformed
        with self.assertRaises(panel.ProtocolError):
            self.board.call(self.request)

    def test_motion(self):
        self.world.receive=lambda *args:self.packet()
        self.assertEqual(self.board.call(dict(self.request,op="motion",to=[-23,17]))["coords"]["P1"],(2300,4400))
        self.assertEqual(self.world.send.call_args.args[1][-2:],bytes([233,17]))
        for bad in ([128,0],[0,True],[1.3,1]):
            with self.assertRaises(ValueError):
                self.board.call(dict(self.request,op="motion",to=bad))
