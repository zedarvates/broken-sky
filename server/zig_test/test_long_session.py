import sys
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from long_session import LongSession, ProtocolError


class Socket:
    def __init__(self):
        self.sent = []

    def settimeout(self, value):
        pass

    def sendall(self, packet):
        self.sent.append(packet)

    def close(self):
        pass


class EnduranceSessionTests(unittest.TestCase):
    def setUp(self):
        self.session = LongSession(Socket())
        self.session._admitted = True
        with patch("long_session.time.monotonic", return_value=0):
            self.session.send(13, b"\x00\x03one")

    def test_rotate_twice_on_same_stream(self):
        world = self.session
        world.runtime = 27
        with patch("long_session.time.monotonic", return_value=2399):
            world.renew_if_due()
        self.assertEqual(len(world.stream.sent), 1)
        for t, previous, new in ((2400, b"one", b"two"), (4800, b"two", b"three")):
            with patch("long_session.time.monotonic", return_value=t), patch.object(
                    world, "receive", return_value=b"\x01" + new) as response:
                world.renew_if_due()
                response.assert_called_once_with(16, 5)
            self.assertEqual(world.stream.sent[-1][4:], b"\x00\x0f" + previous)
        self.assertEqual(world.runtime, 27)
        self.assertEqual(world.renewals, 2)
        world.close()
        self.assertIsNone(world._access)

    def test_lost_reply_does_not_retry_revoked_token(self):
        with patch("long_session.time.monotonic", return_value=3000), patch.object(
                self.session, "receive", side_effect=TimeoutError):
            with self.assertRaises(TimeoutError):
                self.session.renew_if_due()
            with self.assertRaises(ProtocolError):
                self.session.renew_if_due()
        self.assertEqual(len(self.session.stream.sent), 2)

    def test_refused_or_empty_or_unchanged_token_is_fatal(self):
        for bad in (b"", b"\x01", b"\x00no", b"\x01one"):
            with self.subTest(reply=bad):
                self.setUp()
                with patch("long_session.time.monotonic", return_value=3000), patch.object(
                        self.session, "receive", return_value=bad):
                    with self.assertRaises(ProtocolError):
                        self.session.renew_if_due()
                self.assertIsNone(self.session._access)
                self.assertEqual(self.session.renewals, 0)
