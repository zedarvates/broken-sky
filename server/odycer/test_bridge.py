"""Transport contract tests. No account, external server or database required."""
import io
import os
import ssl
import struct
import unittest
from unittest.mock import MagicMock, patch

from server.odycer.bridge import Provider, _exchange, _status
from server.accounts.accounts import auth


def frame(code, data):
    return struct.pack("!IH", 2 + len(data), code) + data


HELLO = frame(2, b"\x01" + bytes(10))
SUCCESS = struct.pack("!BQH", 1, 42, 3) + b"jwt"


class Stream:
    def __init__(self, response):
        self.data = io.BytesIO(response)
        self.requests = []

    def sendall(self, packet):
        self.requests.append(packet)

    def settimeout(self, seconds):
        assert 0 < seconds <= 6

    def recv(self, size):
        return self.data.read(min(2, size))


class BridgeTests(unittest.TestCase):
    def test_fragmented_frames_and_exact_requests(self):
        stream = Stream(HELLO + frame(11, SUCCESS))
        self.assertEqual(_exchange(stream, b"Sky", b"sample"), 42)
        self.assertEqual(stream.requests, [frame(1, b"\x051.0.0"), frame(10, b"\x03Sky\x06sample")])

    def test_refusal(self):
        self.assertIsNone(_exchange(Stream(HELLO + frame(11, b"\0\0\0")), b"Sky", b"sample"))

    def test_invalid_handshake_never_sends_login(self):
        for data in (b"", frame(2, b"\1"), frame(3, b"\1"), struct.pack("!IH", 65537, 2)):
            stream = Stream(data)
            with self.assertRaises(OSError):
                _exchange(stream, b"Sky", b"sample")
            self.assertEqual(len(stream.requests), 1)

    def test_reject_invalid_success(self):
        for data in (SUCCESS[:-1], SUCCESS + b"x", b"\2" + SUCCESS[1:],
                     struct.pack("!BQH", 1, 0, 3) + b"jwt", struct.pack("!BQH", 1, 42, 0)):
            with self.assertRaises(OSError):
                _exchange(Stream(HELLO + frame(11, data)), b"Sky", b"sample")

    def test_unexpected_or_interrupted_response(self):
        for data in (frame(12, SUCCESS), frame(11, SUCCESS)[:-1], frame(11, b"")):
            with self.assertRaises(OSError):
                _exchange(Stream(HELLO + data), b"Sky", b"sample")

    @patch.dict(os.environ, {"BS_ODYCER_HOST": "localhost", "BS_ODYCER_PORT": "9001",
                             "BS_ODYCER_ISSUER": "test", "BS_ODYCER_CA": ""})
    def test_tls_verifies_hostname_and_chain(self):
        provider = Provider()
        self.assertTrue(provider.context.check_hostname)
        self.assertEqual(provider.context.verify_mode, ssl.CERT_REQUIRED)
        os.environ["BS_ODYCER_ISSUER"] = "ambiguous:1"
        with self.assertRaises(ValueError):
            Provider()


class StatusTests(unittest.TestCase):
    def test_population_is_not_the_unreal_realm_count(self):
        stream = Stream(frame(249, struct.pack("!IH", 1234, 5) + b"3.0.0"))
        self.assertEqual(_status(stream), {"odycer_sessions": 1234, "odycer_version": "3.0.0"})
        self.assertEqual(stream.requests, [frame(248, b"")])

    def test_bad_version_or_length(self):
        for version in (b"", b"longer", b"\x00", b"\xff", b"\n"):
            with self.assertRaises(OSError):
                _status(Stream(frame(249, struct.pack("!IH", 2, 1) + version)))

    @patch.dict(os.environ, {"BS_ODYCER_HOST": "localhost", "BS_ODYCER_PORT": "9001",
                             "BS_ODYCER_ISSUER": "test", "BS_ODYCER_CA": "",
                             "BS_ODYCER_GAME_PORT": "0"})
    @patch("server.odycer.bridge.socket.create_connection")
    def test_disabled_cached_and_offline(self, connect):
        provider = Provider()
        self.assertEqual(provider.game_status(), {})
        connect.assert_not_called()
        provider.game_port = 9002
        provider.context = MagicMock()
        provider.context.wrap_socket.return_value.__enter__.return_value = Stream(
            frame(249, struct.pack("!IH", 0, 5) + b"3.0.0"))
        first = provider.game_status()
        self.assertEqual(first["odycer_sessions"], 0)
        first.clear()
        self.assertEqual(provider.game_status()["odycer_sessions"], 0)
        self.assertEqual(connect.call_count, 1)
        connect.side_effect = ssl.SSLError()
        provider._expires = 0
        self.assertEqual(provider.game_status(), {"odycer_sessions": -1})
        self.assertEqual(provider.game_status(), {"odycer_sessions": -1})
        self.assertEqual(connect.call_count, 2)


class AccountTests(unittest.TestCase):
    def setUp(self):
        self.db = MagicMock()
        home = MagicMock()
        home.keys.return_value = {"code_key": "test"}
        with patch.object(auth, "Mailer"):
            self.accounts = auth.Accounts(home, self.db)
        self.provider = MagicMock(issuer="dev")
        self.body = {"username": "Sky", "password": "sample"}
        self.address = "127.0.0.1"
        self.conn = self.db.return_value.__enter__.return_value
        self.conn.execute.return_value.fetchone.return_value = None

    def test_disabled_or_invalid_input_never_reaches_provider(self):
        for provider, body in [(None, self.body), (self.provider, {}),
                               (self.provider, dict(self.body, password="é" * 65))]:
            with self.assertRaisesRegex(auth.Refused, "login_refused"):
                self.accounts.odycer_login(provider, body, self.address)
        self.db.assert_not_called()
        self.provider.authenticate.assert_not_called()

    def test_reject_without_session(self):
        with patch.object(auth, "session") as session, patch.object(auth, "throttle"):
            self.conn.execute.return_value.fetchone.return_value = (1,)
            self.provider.authenticate.side_effect = [None, ssl.SSLError()]
            for why in ("login_refused", "odycer_unavailable"):
                with self.assertRaisesRegex(auth.Refused, why):
                    self.accounts.odycer_login(self.provider, self.body, self.address)
            session.assert_not_called()

    def test_mapping_uses_verified_id_and_issuer(self):
        self.provider.authenticate.return_value = 42
        self.conn.execute.return_value.fetchone.side_effect = [None, None, (1,), (77,)]
        result = self.accounts.odycer_login(self.provider, dict(self.body, account=12), self.address)
        self.assertEqual(result["account"], 77)
        self.assertEqual(set(result), {"account", "session"})
        calls = self.conn.execute.call_args_list
        self.assertEqual([c.args[1] for c in calls if "INSERT INTO accounts" in c.args[0]], [("dev:42",)])

    def test_throttle_precedes_login(self):
        with patch.object(auth, "throttle", side_effect=auth.Refused("too_fast")):
            with self.assertRaisesRegex(auth.Refused, "too_fast"):
                self.accounts.odycer_login(self.provider, self.body, self.address)
        self.provider.authenticate.assert_not_called()
