"""Transport policy for the accounts service's connections to Odycer."""
import logging
import time
import socket
import ssl

from odycer.bridge import Provider


class OdycerSocket(ssl.SSLSocket):
    _world_session = False

    def close(self):
        # World.close already queued logout. Closing a Windows socket with
        # unread snapshots can reset the connection before logout reaches Zig.
        # Bound the entire drain, including a peer that sends continuously.
        try:
            if self._world_session:
                self._world_session = False
                deadline = time.monotonic() + 0.25
                try:
                    while (remaining := deadline - time.monotonic()) > 0:
                        self.settimeout(remaining)
                        if not self.recv(65536):
                            break
                except (TimeoutError, ssl.SSLWantReadError, ssl.SSLZeroReturnError):
                    pass
                self.setblocking(False)
                self.unwrap()
        except OSError:
            pass  # Includes SSLWantReadError after sending close_notify.
        finally:
            super().close()

    def __exit__(self, exc_type, exc_value, traceback):
        # The login server reads until close_notify. A bare close after the
        # reply looks like a truncated frame to its next TLS read.
        try:
            if exc_type is None:
                self.settimeout(0.5)
                self.unwrap()
        except OSError:
            # The peer may have already closed. Never retry a completed login.
            pass
        finally:
            self.close()


class AccountProvider(Provider):
    def __init__(self):
        super().__init__()
        self.context.sslsocket_class = OdycerSocket


def prepare_world_stream(stream):
    if isinstance(stream, OdycerSocket):
        stream._world_session = True
    # During level loading the idle heartbeat drains snapshots only once per
    # second. Leave room for that burst without shrinking larger OS buffers.
    try:
        if stream.getsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF) < 1024 * 1024:
            stream.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 1024 * 1024)
    except OSError as exc:
        logging.warning("Cannot size the Odycer receive buffer: %s", exc)
