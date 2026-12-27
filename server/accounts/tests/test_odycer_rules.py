"""Transport only. The Zig handler must independently authorize and validate every request."""
import struct
import threading
import unittest
from unittest.mock import Mock

from accounts.odycer_market import Gateway
from odycer.gateway import Link
from odycer.world import ProtocolError, WEST_FIELD


class RulesBridge(unittest.TestCase):
    template = '{"version":1,"values":{"xp_percent":100}}'
    proposed = '{"version":1,"values":{"xp_percent":110},"base_values":{"xp_percent":100}}'

    def setUp(self):
        self.gateway = Gateway.__new__(Gateway)
        self.gateway.lock = threading.Lock()
        self.world = Mock(runtime=42, nonce=0x10203040, zone=WEST_FIELD)
        self.gateway.links = {"A"*43: Link(self.world)}
        self.header = struct.pack("!BBI", 1, 0, self.world.nonce)
        self.world.receive.return_value = self.header + self.template.encode()

    def call(self, **fields):
        return self.gateway.call("/uo/rules", dict({"session": "A"*43, "ask": 1}, **fields), lambda _: None)

    def test_read_and_write(self):
        self.assertIn("/uo/rules", Gateway.paths)
        self.assertEqual(self.call(), {"template": self.template})
        self.world.send.assert_called_once_with(512, self.header)
        self.world.receive.assert_called_once_with(512)
        self.assertEqual(self.call(template=self.proposed), {"template": self.template})
        self.world.send.assert_called_with(512, b"\x01\x01\x10\x20\x30\x40" + self.proposed.encode())

    def test_write_needs_matching_base_keys_and_integer_values(self):
        for data in (self.template, self.proposed.replace("100", "false"),
                     self.proposed.replace("110", "null"), self.proposed.replace("xp_percent", "bad", 1)):
            with self.assertRaises(ValueError):
                self.call(template=data)
        self.world.send.assert_not_called()

    def test_no_client_authority(self):
        with self.assertRaises(KeyError):
            self.call(session="B"*43)
        for request in ({"role": "admin"}, {"admin": True}, {"template": ""}, {"template": {}},
                        {"template": "{"}, {"template": "é"*18000}, {"template": self.template.replace("1,", "true,")}):
            with self.assertRaises(ValueError):
                self.call(**request)
        self.world.zone = None
        with self.assertRaises(ValueError):
            self.call()
        self.world.send.assert_not_called()

    def test_refusal_exposes_no_document(self):
        self.world.receive.return_value = b"\x01\x01" + self.header[2:] + self.template.encode()
        self.assertEqual(self.call(), {"denied": True})
        self.assertEqual(self.call(template=self.proposed), {"denied": True})
        self.world.close.assert_not_called()

    def test_stale_nonce_invalidates_transport(self):
        self.world.receive.return_value = self.header[:2] + bytes(4) + self.template.encode()
        with self.assertRaises(ProtocolError):
            self.call()
        self.world.close.assert_called_once()
        self.assertFalse(self.gateway.links)

    def test_invalid_response(self):
        self.world.receive.return_value = self.header + b"{}"
        with self.assertRaises(ProtocolError):
            self.call()
