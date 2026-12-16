import struct
import unittest
from unittest.mock import Mock, patch

from .gateway import Gateway
from .inventory import decode
from .world import ProtocolError


def frame(*rows):
    return struct.pack("!4sQI", b"\xffIH\x02", 2**64 - 1, len(rows)) + b"".join(rows)


def stack(uid=1, name=b"Bread", count=2, equipped=0):
    return struct.pack("!IIB", uid, 0xffffffff, len(name)) + name + struct.pack(
        "!IIIBBBBII", count, 3, 5, 2, 4, equipped, 0 if equipped else 255, 7, 9)


class InventoryTests(unittest.TestCase):
    def test_native_stacks(self):
        bag = decode(frame(stack(), stack(2, "Écu".encode(), 1, 1)))
        self.assertEqual(bag["silver"], str(2**64 - 1))
        bread, shield = bag["items"]
        self.assertEqual((bread["quantity"], bread["healing"], bread["slot"]), (2, 7, None))
        self.assertEqual((shield["id"], shield["template"], shield["name"], shield["slot"],
                          shield["equipped"], shield["defense"]), ("2", "4294967295", "Écu", 0, True, 9))

    def test_reject_incomplete_or_ambiguous_frames(self):
        valid = frame(stack(), stack(2))
        for data in [valid[:i] for i in range(len(valid))] + [
                valid + b"!", b"?" + valid[1:], frame(stack(), stack()), frame(stack(count=0)),
                frame(stack(name=b"\xff")), frame(stack(equipped=2))]:
            with self.assertRaises(ProtocolError):
                decode(data)

    def test_selected_owner_only_and_fail_closed(self):
        gateway = Gateway(Mock(game_port=1234), "ab" * 32)
        self.addCleanup(gateway.close)
        world = Mock(runtime=0, nonce=0)
        with patch("server.odycer.gateway.World.connect", return_value=world):
            session = gateway.login("player", "sample")

        def read(**fields):
            return gateway.call("/uo/inventory", dict(session, **fields), lambda key: None)

        with self.assertRaises(ValueError):
            read()
        world.runtime, world.nonce = 123, 42
        for key in ("actor", "hero", "quantity", "silver", "action", "item"):
            with self.assertRaises(ValueError):
                read(**{key: 1})
        world.send.assert_not_called()
        world.receive.side_effect = [frame(), b"invalid"]
        self.assertEqual(read()["items"], [])
        world.send.assert_called_once_with(50, bytes([0, 5, 0, 0, 0, 42]))
        world.receive.assert_called_once_with(51)
        with self.assertRaises(ProtocolError):
            read()
        world.close.assert_called_once()
        with self.assertRaises(KeyError):
            read()
