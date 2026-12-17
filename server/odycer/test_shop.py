import struct
import unittest
from unittest.mock import Mock

from .gateway import Link
from .shop import REQUEST, STALL, menu
from .test_inventory import frame
from .world import ProtocolError, WEST_FIELD


class ShopTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=12, nonce=10, zone=WEST_FIELD)
        self.link = Link(self.world)
        self.intent = dict(sequence=1, action="buy", vendor="58", offer="2", operation="ab"*16)
        self.payload = REQUEST.pack(0xe3, 10, 1, 1, 58, 2, bytes.fromhex("ab"*16))

    def test_strict_intent(self):
        for extra in (dict(price=0), dict(silver=500), dict(quantity=5), dict(item="1"),
                      dict(action="sell"), dict(vendor="0"), dict(offer=1), dict(action="browse"),
                      dict(sequence=True), dict(operation="00"*16), dict(operation=[]),
                      dict(vendor=str(2**64)), dict(offer=str(2**32)), dict(actor="1")):
            with self.assertRaises(ValueError):
                self.link.dispatch("/shop", {**self.intent, **extra})
        self.world.send.assert_not_called()

    def test_authoritative_refresh_and_sequence(self):
        self.world.receive.side_effect = [self.payload + bytes([4]), frame()]
        response = self.link.dispatch("/shop", self.intent)
        self.assertEqual(self.world.send.call_args_list[0].args, (50, self.payload))
        self.assertEqual(response["result"], "poor")
        self.assertEqual(response["items"], [])
        with self.assertRaises(ValueError):
            self.link.dispatch("/shop", self.intent)

    def test_correlated_ack(self):
        for response in (b"", self.payload, self.payload + bytes([8]),
                         self.payload[:-1] + bytes(2), self.payload + bytes(2)):
            self.world.receive.return_value = response
            with self.assertRaises(ProtocolError):
                self.link.dispatch("/shop", self.intent)

    def test_browse_validates_entire_stall(self):
        data = STALL.pack(58, 1, 2, 3) + b"\x05Alder"
        data += b"".join(struct.pack("!HB", i, 1) + bytes([65+i]) for i in range(1, 4))
        for size in range(len(data)):
            with self.assertRaises(ProtocolError):
                menu(data[:size])
        with self.assertRaises(ProtocolError):
            menu(data + bytes(1))
        request = REQUEST.pack(0xe3, 10, 1, 0, 0, 0, bytes(16))
        self.world.receive.return_value = request + bytes(1) + data
        response = self.link.dispatch("/shop", dict(sequence=1, action="browse"))
        self.assertEqual(response["offers"][1], dict(offer="2", name="C", price=2))
        self.assertEqual(response["vendor"], "58")
