"""Login socket shutdown and capacity for bursts of Zig world snapshots."""
import os
import socket
import ssl
import unittest
from unittest.mock import Mock, patch

from accounts.service import AccountProvider
from accounts.odycer_transport import OdycerSocket, prepare_world_stream


class OdycerTransportTests(unittest.TestCase):
    @patch.dict(os.environ, {"BS_ODYCER_HOST": "localhost", "BS_ODYCER_PORT": "2106",
                             "BS_ODYCER_ISSUER": "test", "BS_ODYCER_GAME_PORT": "8106",
                             "BS_ODYCER_CA": ""})
    def test_only_issuer_context_uses_graceful_sockets(self):
        context = AccountProvider().context
        self.assertIs(context.sslsocket_class, OdycerSocket)
        self.assertIs(ssl.create_default_context().sslsocket_class, ssl.SSLSocket)
        self.assertTrue(context.check_hostname)
        self.assertEqual(context.verify_mode, ssl.CERT_REQUIRED)

    def test_clean_login_sends_close_notify_with_a_deadline(self):
        stream = Mock()
        OdycerSocket.__exit__(stream, None, None, None)
        stream.settimeout.assert_called_once_with(0.5)
        stream.unwrap.assert_called_once_with()
        stream.close.assert_called_once_with()

    def test_peer_timeout_still_closes_descriptor(self):
        stream = Mock()
        stream.unwrap.side_effect = TimeoutError
        OdycerSocket.__exit__(stream, None, None, None)
        stream.close.assert_called_once_with()

    def test_failed_exchange_closes_without_waiting(self):
        stream = Mock()
        self.assertFalse(OdycerSocket.__exit__(stream, OSError, OSError(), None))
        stream.unwrap.assert_not_called()
        stream.close.assert_called_once_with()

    def test_world_logout_sends_one_alert_without_waiting(self):
        stream = OdycerSocket.__new__(OdycerSocket)
        with patch.object(stream, "getsockopt", return_value=2**21), \
             patch.object(stream, "setblocking") as blocking, \
             patch.object(stream, "unwrap", side_effect=ssl.SSLWantReadError) as alert, \
             patch.object(ssl.SSLSocket, "close") as close:
            prepare_world_stream(stream)
            stream.close()
            stream.close()
            blocking.assert_called_once_with(False)
            alert.assert_called_once_with()
            self.assertEqual(close.call_count, 2)

    def test_small_world_receive_window_is_expanded(self):
        stream = Mock()
        stream.getsockopt.return_value = 65536
        prepare_world_stream(stream)
        stream.setsockopt.assert_called_once_with(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024 * 1024)

    def test_larger_receive_window_is_preserved(self):
        stream = Mock()
        stream.getsockopt.return_value = 2 * 1024 * 1024
        prepare_world_stream(stream)
        stream.setsockopt.assert_not_called()
