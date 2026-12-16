import struct
import unittest
from unittest.mock import Mock, patch

from .gateway import Gateway, Link
from .inventory import FOOD, decode
from .world import ProtocolError, WEST_FIELD


def frame(*rows):
    return struct.pack("!4sQI", b"\xffIH\x02", 2**64 - 1, len(rows)) + b"".join(rows)


def stack(uid=1, name=b"Bread", count=2, equipped=0):
    return struct.pack("!IIB", uid, 0xffffffff, len(name)) + name + struct.pack(
        "!IIIBBBBII", count, 3, 5, 2, 4, equipped, 0 if equipped else 255, 7, 9)


class InventoryTests(unittest.TestCase):
    def test_consume_is_intent_only(self):
        world = Mock(runtime=12, nonce=42, zone=WEST_FIELD)
        link = Link(world)
        intent = dict(sequence=1, item="99", operation="ab"*16)
        for extra in (dict(sequence=True), dict(item=99), dict(item="0"), dict(item=str(2**32)),
                      dict(operation="0"*32), dict(operation="ab"), dict(operation=None),
                      dict(duration=1), dict(quantity=2), dict(heal=20), dict(actor="1")):
            with self.assertRaises(ValueError):
                link.dispatch("/consume", {**intent, **extra})
        world.send.assert_not_called()
        request = FOOD.pack(0xe2, 42, 1, 99, bytes.fromhex(intent["operation"]))
        world.receive.side_effect = [request + bytes([6]), frame(stack(99, count=1))]
        result = link.dispatch("/consume", intent)
        self.assertEqual(result["result"], "replayed")
        self.assertEqual(result["items"][0]["quantity"], 1)
        self.assertEqual(world.send.call_args_list[0].args, (50, request))
        with self.assertRaises(ValueError):
            link.dispatch("/consume", intent)

    def test_consume_requires_matching_receipt(self):
        world = Mock(runtime=12, nonce=42, zone=WEST_FIELD)
        link = Link(world)
        request = FOOD.pack(0xe2, 42, 1, 99, bytes(16))
        for response in (request, request + bytes([0]), request[:-1] + bytes([1, 8])):
            world.receive.return_value = response
            with self.assertRaises(ProtocolError):
                link.dispatch("/consume", dict(sequence=1, item="99", operation="0"*31+"1"))

    def test_equipment_uses_only_an_instance_and_returns_fresh_bag(self):
        world = Mock(runtime=12, nonce=42)
        link = Link(world)
        intent = dict(sequence=1, action="equip", item="4294967295")
        for invalid in [dict(sequence=True), dict(sequence=0), dict(sequence=2**31),
                        dict(action=[]), dict(action="toggle"), dict(actor="1"), dict(slot=3),
                        dict(quantity=1), dict(item="0"), dict(item="01"), dict(item=1),
                        dict(item="4294967296"), dict(template="42")]:
            with self.assertRaises(ValueError):
                link.dispatch("/equipment", {**intent, **invalid})
        world.send.assert_not_called()
        world.receive.side_effect = [b"\x01", frame(stack(0xffffffff, count=1, equipped=1)),
                                     b"\x02", frame(stack(0xffffffff, count=1))]
        self.assertTrue(link.dispatch("/equipment", intent)["items"][0]["equipped"])
        self.assertEqual(world.send.call_args_list[0].args, (50, struct.pack("!BBIII", 225, 1, 42, 1, 0xffffffff)))
        with self.assertRaises(ValueError):
            link.dispatch("/equipment", intent)
        self.assertFalse(link.dispatch("/equipment", dict(intent, sequence=2, action="unequip"))["items"][0]["equipped"])
        self.assertEqual(world.send.call_count, 4)

    def test_equipment_refusal_refreshes_and_inconsistent_ack_fails(self):
        world = Mock(runtime=12, nonce=3)
        link = Link(world)
        for i, status in enumerate(("changed", "stale", "unavailable")):
            world.receive.side_effect = [bytes((255, 69, i)), frame()]
            reply = link.dispatch("/equipment", dict(sequence=i+1, action="equip", item="7"))
            self.assertEqual((reply["result"], reply["items"]), (status, []))
        for ack in (b"", b"\x02", b"\xffE\x03", b"\x01"):
            world.receive.side_effect = [ack, frame()]
            with self.assertRaises(ProtocolError):
                link.dispatch("/equipment", dict(sequence=4, action="equip", item="7"))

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
