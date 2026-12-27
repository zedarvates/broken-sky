"""Transport tests only. No simulated debit is evidence of a Zig sale."""
import struct
import threading
import unittest
from unittest.mock import Mock

from accounts.odycer_market import ACTIONS, Gateway, ROW, encode, market, page
from odycer.gateway import Link
from odycer.shop import REQUEST
from odycer.world import ProtocolError, WEST_FIELD


class MarketTests(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.gateway.links = {}
        self.players = []
        for i in range(2):
            world = Mock(runtime=i+1, nonce=10+i, zone=WEST_FIELD)
            key = chr(65+i)*43
            self.gateway.links[key] = Link(world)
            self.players.append((key, world))

    def exchange(self, who, seq, action, payload, status=0, **kwargs):
        key, world = self.players[who]
        body = dict(session=key, sequence=seq, action=action, **kwargs)
        if action not in ("browse", "inbox"):
            body["operation"] = "ab"*16
        frame = encode(world, body)
        world.receive.side_effect = [frame+bytes([status])+payload, struct.pack("!4sQI", b"\xffIH\x02", 50, 0)]
        result = self.gateway.call("/uo/market", body, lambda k: self.assertEqual(k, key))
        world.send.assert_any_call(50, frame)
        self.assertEqual(result["silver"], "50")
        self.assertEqual(REQUEST.unpack(frame)[:4], (227, world.nonce, seq, ACTIONS.index(action)+3))
        return result, REQUEST.unpack(frame)

    def test_two_links_post_browse_buy(self):
        lot = 2**59+17
        result, wire = self.exchange(0, 1, "post", lot.to_bytes(8, "big"), item="42", quantity=3, unit=7)
        self.assertEqual(wire[4:], (3 << 32 | 7, 42, bytes.fromhex("ab"*16)))
        self.assertEqual(result["lot"], str(lot))
        for i in (0, 1):
            data = bytes([1, 0])+ROW.pack(lot, 42, 8, 3, 7, 2000000000, 1-i, 4)+b"Ring"
            view, _ = self.exchange(i, 2, "browse", data)
            self.assertEqual(view["listings"][0]["mine"], not i)
            self.assertEqual(view["listings"][0]["lot"], str(lot))
        bought, wire = self.exchange(1, 3, "buy", b"", lot=str(lot), quantity=3, unit=7)
        self.assertEqual(wire[4:6], (lot, 21))
        self.assertEqual(bought["lot"], str(lot))
        refused, _ = self.exchange(0, 3, "withdraw", b"", 5, lot=str(lot))
        self.assertEqual(refused["result"], "conflict")

    def test_parcel_and_claim(self):
        mail = 2**64-3
        payload = bytes([1,0])+struct.pack("!QQIB",mail,2,0,4)+b"Sale"
        view, _ = self.exchange(0,1,"inbox",payload)
        self.assertEqual(view["parcels"],[dict(mail=str(mail),amount="2",quantity=0,name="Sale")])
        result, wire = self.exchange(0,2,"claim",b"",mail=str(mail))
        self.assertEqual(wire[4:6], (mail,0))
        self.assertEqual(result["mail"],str(mail))
        denied,_ = self.exchange(1,1,"browse",b"",8)
        self.assertEqual(denied["result"],"distant")

    def test_invalid_claims(self):
        for extra in (dict(mail="0"),dict(mail=str(2**64)),dict(mail="1",amount=9),dict(mail="1",recipient="2")):
            with self.assertRaises(ValueError):
                self.exchange(0,1,"claim",b"",**extra)
        with self.assertRaises(ProtocolError):
            self.exchange(0,2,"inbox",bytes([1,0]))

    def test_refusals(self):
        for status, expected in enumerate(("stale", "unavailable", "poor", "full", "conflict", "busy", "unknown"), 1):
            result, _ = self.exchange(0, status, "post", b"", status, item="21", quantity=2, unit=11)
            self.assertEqual(result["result"], expected)
            self.assertNotIn("lot", result)

    def test_validation_before_send(self):
        key, world = self.players[0]
        body = dict(session=key, sequence=2, action="post", operation="ab"*16, item="1", quantity=1, unit=4)
        for change in (dict(sequence=True), dict(item="0"), dict(unit=-1), dict(quantity=0),
                       dict(unit=True), dict(quantity=2**31-1), dict(operation="0"*32), dict(actor="1")):
            with self.assertRaises(ValueError):
                market(self.gateway.links[key], {**body, **change})
        self.gateway.links[key].shop_id = 2
        with self.assertRaises(ValueError):
            market(self.gateway.links[key], body)
        world.send.assert_not_called()

    def test_wrong_echo_closes_only_faulty_link(self):
        key, world = self.players[0]
        world.receive.return_value = bytes(41)
        with self.assertRaises(ProtocolError):
            self.gateway.call("/uo/market", dict(session=key, sequence=1, action="browse"), lambda k: None)
        world.close.assert_called_once()
        self.assertEqual(list(self.gateway.links), [self.players[1][0]])

    def test_page(self):
        def row(i):
            return ROW.pack(i, 1, 8, 1, 5, 2000000000, 0, 1)+b"x"
        payload = bytes([3, 1])+row(7)+row(6)+row(5)
        self.assertTrue(page(payload, "8")["more"])
        for bad in (b"", bytes([0, 1]), payload[:20], payload+b"x", payload[:-1]+b"\xff",
                    bytes([2, 0])+row(2)+row(2), bytes([1, 0])+row(0)):
            with self.assertRaises(ProtocolError):
                page(bad, None)
        with self.assertRaises(ProtocolError):
            page(payload, "7")
