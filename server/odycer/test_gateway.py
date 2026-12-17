import time
import unittest
from unittest.mock import Mock, patch

from .gateway import Gateway
from .world import ProtocolError, WEST_FIELD


class GatewayTests(unittest.TestCase):
    def setUp(self):
        self.gateway = Gateway(Mock(game_port=1234), "ab" * 32)
        self.addCleanup(self.gateway.close)
        self.world = Mock(runtime=0, nonce=0, generation=0, players={})
        with patch("server.odycer.gateway.World.connect", return_value=self.world):
            self.key = self.gateway.login("player", "sample")["session"]

    def request(self, path, **body):
        return self.gateway.call("/uo/" + path, {"session": self.key, **body}, lambda key: None)

    def test_isolated_opaque_handle(self):
        with self.assertRaises(KeyError):
            self.request("heroes", session="A" * 43)
        self.world.list_characters.assert_not_called()
        self.world.list_characters.return_value = {2**60+1: {"name": "Sky"}}
        self.assertEqual(self.request("heroes")["heroes"][0]["id"], str(2**60+1))
        self.request("logout")
        self.world.close.assert_called_once()
        with self.assertRaises(KeyError):
            self.request("heroes")

    def test_expired_or_failed_link_is_closed(self):
        self.gateway.links[self.key].last = time.monotonic() - 61
        with self.assertRaises(KeyError):
            self.request("heroes")
        self.world.close.assert_called_once()

    def test_loading_heartbeat_does_not_extend_idle_lease(self):
        link = self.gateway.links[self.key]
        link.last -= 10
        before = link.last
        self.world.receive.return_value = bytes(10)
        self.gateway._maintain(self.key, link)
        self.world.send.assert_called_once_with(254)
        self.world.receive.assert_called_once_with(253, 2)
        self.assertEqual(link.last, before)
        link.last -= 60
        self.gateway._maintain(self.key, link)
        self.world.close.assert_called_once()

    def test_invalid_heartbeat_revokes_link(self):
        link = self.gateway.links[self.key]
        link.last -= 10
        self.world.receive.return_value = b""
        self.gateway._maintain(self.key, link)
        self.assertNotIn(self.key, self.gateway.links)

    def test_idle_world_drains_without_simulating_input(self):
        self.world.runtime = 44
        self.world.receive.return_value = bytes(10)
        link = self.gateway.links[self.key]
        link.last -= 2
        self.gateway._maintain(self.key, link)
        self.world.send.assert_called_once_with(254)
        self.world.receive.assert_called_once_with(253, 2)
        self.world.move.assert_not_called()
        self.assertEqual(link.input_id, 0)

    def test_protocol_failure_evicts_stream(self):
        self.world.list_characters.side_effect = ProtocolError()
        with self.assertRaises(ProtocolError):
            self.request("heroes")
        self.assertNotIn(self.key, self.gateway.links)

    def test_terrain_is_bound_to_the_selected_world(self):
        digest = "bc"*32
        self.world.zone = digest
        for extra in ({"position": [1, 0, 0]}, {"zone": None}, {"zone": digest.upper()}, {"height": 2.77}):
            with self.assertRaises(ValueError):
                self.request("enter", hero="3", **extra)
        self.world.enter.assert_not_called()
        self.assertEqual(self.request("enter", hero="3", zone=digest)["zone"], digest)
        self.world.enter.assert_called_once_with(3, digest)

    def test_primary_comes_from_selected_character(self):
        self.world.zone = WEST_FIELD
        for key in ("class", "primary", "skill"):
            with self.assertRaises(ValueError):
                self.request("enter", hero="3", zone=WEST_FIELD, **{key: "sk_quick_shot"})
        self.world.enter.assert_not_called()
        for native, primary in (("ranger", "sk_quick_shot"), ("warrior", "sk_hew"),
                                ("healer", "sk_dawn_spark"), ("adventurer", "sk_twin_cut"), ("mage", "sk_rune_bolt")):
            self.world.hero_class = native
            self.assertEqual(self.request("enter", hero="3", zone=WEST_FIELD)["primary"], primary)

    def test_mismatched_selection_revokes_link(self):
        self.world.zone = "ab"*32
        with self.assertRaises(OSError):
            self.request("enter", hero="3", zone="cd"*32)
        self.assertNotIn(self.key, self.gateway.links)
        self.world.close.assert_called_once()

    def test_no_client_state_or_replays(self):
        self.world.runtime = 9
        self.world.position = (1, 2, 3)
        self.world.players = {9: (0, 0, 0), 11: (1, 2, 4)}
        self.world.move.return_value = 0
        data = dict(dx=1, dz=0, sequence=1)
        for field in ("x", "speed", "time", "actor", "position"):
            with self.assertRaises(ValueError):
                self.request("input", **data, **{field: 2})
        answer = self.request("input", **data)
        self.assertEqual(answer["position"], (1, 2, 3))
        self.assertEqual(answer["peers"], [{"actor": "11", "position": (1, 2, 4)}])
        with self.assertRaises(ValueError):
            self.request("input", **data)
        self.world.move.assert_called_once_with(1, 0)
