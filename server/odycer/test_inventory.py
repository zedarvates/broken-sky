import struct
import unittest
from unittest.mock import Mock, patch

from .gateway import Gateway, Link
from .inventory import FOOD, decode
from .world import ProtocolError, WEST_FIELD, World, shop_balance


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

class WalletTests(unittest.TestCase):
    def test_exact_unsigned_balances(self):
        for value in (0, 2**53 + 1, 2**64 - 1):
            self.assertEqual(shop_balance(struct.pack("!QI", value, 0)), str(value))

    def test_action_framing(self):
        packet = struct.pack("!QII", 73, 1, 11) + b"name_change"
        self.assertEqual(shop_balance(packet), "73")
        for raw in [packet[:i] for i in range(len(packet))] + [
                packet + b"!", packet[:-1] + bytes([255]), struct.pack("!QI", 1, 33),
                struct.pack("!QII", 1, 1, 0)]:
            with self.assertRaises(ProtocolError):
                shop_balance(raw)

    def test_interleaved_snapshot_is_scoped_and_invalidated(self):
        import io
        from .inventory import inventory

        def packet(op, raw):
            return struct.pack("!IH", 2 + len(raw), op) + raw

        stream = Mock()
        ack = packet(51, frame())
        stream.recv.side_effect = io.BytesIO(
            ack + packet(114, struct.pack("!QI", 0, 0)) + ack +
            packet(114, struct.pack("!QI", 19, 0)) + ack + packet(114, b"bad") + ack).read
        world = World(stream)
        world.runtime = world.nonce = 1
        self.assertNotIn("gems", inventory(world))
        self.assertEqual(inventory(world)["gems"], "0")
        self.assertEqual(inventory(world)["gems"], "19")
        self.assertIsNone(World(Mock()).shop_gems)
        self.assertNotIn("gems", inventory(world))


class TitleTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=17)
        self.link = Link(self.world)
        self.body = dict(ask=1, session="test", sequence=1, action="equip", title=9)
        self.header = struct.pack("!BBIII", 228, 1, 17, 1, 9)
        self.row = struct.pack("!IBB", 9, 1, 3) + b"Sky"

    def test_select_and_replay(self):
        self.world.receive.return_value = self.header + bytes([0, 1]) + self.row
        self.assertEqual(self.link.dispatch("/titles", self.body)["active"], 9)
        self.assertRaises(ValueError, self.link.dispatch, "/titles", self.body)
        self.world.send.assert_called_once_with(50, self.header)

    def test_bad_rows(self):
        for suffix in (bytes([0, 1]), bytes([0, 2]) + self.row * 2,
                       bytes([0, 0]), bytes([0, 1]) + self.row + b"x"):
            self.world.receive.return_value = self.header + suffix
            self.assertRaises(ProtocolError, self.link.dispatch, "/titles", self.body)

    def test_bad_action(self):
        for fields in (dict(title=True), dict(title=0), dict(action="grant"), dict(actor=1)):
            self.assertRaises(ValueError, self.link.dispatch, "/titles", self.body | fields)
        self.world.send.assert_not_called()


class HonorVisibilityTests(unittest.TestCase):
    def test_selected_title_appears_only_in_visible_roster_and_clears(self):
        import threading
        gateway = Gateway.__new__(Gateway)
        gateway.lock = threading.Lock()
        a, b = [Link(Mock(runtime=n, zone=WEST_FIELD)) for n in (1, 2)]
        gateway.links = {"a": a, "b": b}
        titles = [{"id": 5, "name": "Dawn"}, {"id": 6, "name": "Private"}]
        gateway.decorate(a, "/uo/titles", dict(titles=titles, active=5))

        def view():
            data = {"peers": [{"actor": "1"}, {"actor": "3"}]}
            gateway.decorate(b, "/uo/input", data)
            return data["peers"]

        self.assertEqual(view(), [{"actor": "1", "title": "Dawn"}, {"actor": "3"}])
        gateway.decorate(a, "/uo/titles", dict(titles=titles, active=0))
        self.assertEqual(view(), [{"actor": "1"}, {"actor": "3"}])
        gateway.decorate(a, "/uo/titles", dict(titles=titles, active=5))
        del gateway.links["a"]
        self.assertNotIn("title", view()[0])


class AchievementTests(unittest.TestCase):
    def setUp(self):
        self.world = Mock(runtime=1, nonce=17)
        self.link = Link(self.world)
        self.header = struct.pack("!BIB", 229, 17, 1)
        self.row = struct.pack("!BIIIBB", 3, 10, 4, 300, 0, 3) + b"Sky"

    def test_partial(self):
        self.world.receive.return_value = self.header + self.row
        row, = self.link.dispatch("/achievements", {})["achievements"]
        self.assertEqual((row["progress"], row["goal"], row["earned"]), (4, 300, False))

    def test_invalid(self):
        for suffix in [self.row[:-1], self.row + b"x", self.row[:13] + bytes([1]) + self.row[14:]]:
            self.world.receive.return_value = self.header + suffix
            self.assertRaises(ProtocolError, self.link.dispatch, "/achievements", {})

    def test_no_client_award(self):
        self.assertRaises(ValueError, self.link.dispatch, "/achievements", {"earned": True})
        self.world.send.assert_not_called()
