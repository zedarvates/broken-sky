"""Transport liveness while two Unreal clients load before world entry."""
import threading
import unittest
from unittest.mock import Mock, patch

from accounts.service import AccountGateway
from odycer.gateway import Link


class ParallelLoading(unittest.TestCase):
    def setUp(self):
        # Drive the same maintenance pass as the reaper with a deterministic clock.
        self.gateway = AccountGateway.__new__(AccountGateway)
        self.gateway.lock = threading.Lock()
        self.gateway.links = {}
        self.peers = []
        for key in ("first", "second"):
            world = Mock(runtime=0)
            world.receive.return_value = bytes(10)
            link = Link(world)
            link.last = 0.
            self.peers.append((key, link))
            self.gateway.links[key] = link

    def sweep(self, now):
        with patch("odycer.gateway.time.monotonic", return_value=now):
            for key, link in list(self.gateway.links.items()):
                with link.lock:
                    self.gateway._maintain(key, link)

    def test_loading_heartbeats_precede_five_second_transport_timeout(self):
        # First sweep just before the old 4 s threshold, then a late sweep.
        last_ping = dict.fromkeys(self.gateway.links, 0.)
        for now in (.85, 1.89, 2.92, 3.97, *(tick + .3 for tick in range(5, 60))):
            self.sweep(now)
            for key, link in self.peers:
                link.world.enter.assert_not_called()
                link.world.move.assert_not_called()
                # Even a pong on this sweep is too late after a 5 s silence.
                self.assertLess(now - last_ping[key], 5., key)
                if link.world.send.called:
                    link.world.send.assert_called_once_with(254)
                    link.world.receive.assert_called_once_with(253, 2)
                    last_ping[key] = now
                    link.world.reset_mock()
        self.assertEqual(len(self.gateway.links), 2)
        for _, link in self.peers:
            self.assertEqual((link.last, link.input_id), (0., 0))
        self.sweep(60.01)
        self.assertFalse(self.gateway.links)

    def test_failing_peer_does_not_evict_the_other_loader(self):
        first, second = self.peers
        first[1].world.receive.side_effect = TimeoutError()
        self.sweep(2.5)
        self.assertEqual(list(self.gateway.links), [second[0]])
        first[1].world.close.assert_called_once()
        second[1].world.receive.assert_called_once_with(253, 2)
        second[1].world.close.assert_not_called()
