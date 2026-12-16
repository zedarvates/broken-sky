"""Verified TLS transport to the Ultimate Odycer Zig LoginServer."""
import os
import socket
import ssl
import struct
import threading
import time


def _read(stream, size, deadline):
    data = bytearray()
    while len(data) < size:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError
        stream.settimeout(remaining)
        chunk = stream.recv(size - len(data))
        if not chunk:
            raise OSError("Incomplete response")
        data.extend(chunk)
    return bytes(data)


def _request(stream, opcode, payload, deadline):
    stream.sendall(struct.pack("!IH", len(payload) + 2, opcode) + payload)
    length, reply = struct.unpack("!IH", _read(stream, 6, deadline))
    if not 3 <= length <= 65536 or reply != opcode + 1:
        raise OSError("Invalid Odycer frame")
    return _read(stream, length - 2, deadline)


def _login(stream, username, password):
    deadline = time.monotonic() + 6
    hello = _request(stream, 1, b"\x051.0.0", deadline)
    if hello != b"\x01" + bytes(10):
        raise OSError("Unsupported LoginServer handshake")
    payload = bytes([len(username)]) + username + bytes([len(password)]) + password
    result = _request(stream, 10, payload, deadline)
    if result[0] == 0:
        return None
    if len(result) < 12:
        raise OSError("Incomplete login")
    status, player, size = struct.unpack_from("!BQH", result)
    if status != 1 or not player or size != len(result) - 11:
        raise OSError("Invalid login")
    return player, result[11:]


def _exchange(stream, username, password):
    # The original Unreal realm mode never forwards the UO token.
    login = _login(stream, username, password)
    return login[0] if login else None


def _status(stream):
    data = _request(stream, 248, b"", time.monotonic() + 2)
    if len(data) < 7:
        raise OSError("Incomplete GameServer status")
    population, length = struct.unpack_from("!IH", data)
    version = data[6:]
    if length != len(version) or length > 64 or not version.isascii() or not version.decode().isprintable():
        raise OSError("Invalid GameServer version")
    return {"odycer_sessions": population, "odycer_version": version.decode("ascii")}


class Provider:
    def __init__(self):
        self.host = os.environ["BS_ODYCER_HOST"]
        self.port = int(os.environ["BS_ODYCER_PORT"])
        self.issuer = os.environ["BS_ODYCER_ISSUER"]
        if not self.issuer.isascii() or not self.issuer.isalnum() or not 1 <= self.port <= 65535:
            raise ValueError("Invalid Ultimate Odycer configuration")
        self.context = ssl.create_default_context(cafile=os.getenv("BS_ODYCER_CA") or None)
        self.game_host = os.getenv("BS_ODYCER_GAME_HOST") or self.host
        self.game_port = int(os.getenv("BS_ODYCER_GAME_PORT", "0"))
        if not 0 <= self.game_port <= 65535:
            raise ValueError("Invalid Ultimate Odycer game port")
        self._lock = threading.Lock()
        self._expires = 0
        self._cached = {}

    def game_status(self):
        if not self.game_port:
            return {}
        # One request per cache interval across all accounts. No game session or credentials.
        with self._lock:
            if time.monotonic() >= self._expires:
                try:
                    with socket.create_connection((self.game_host, self.game_port), timeout=2) as raw:
                        with self.context.wrap_socket(raw, server_hostname=self.game_host) as stream:
                            self._cached = _status(stream)
                except OSError:
                    self._cached = {"odycer_sessions": -1}
                self._expires = time.monotonic() + 10
            return self._cached.copy()

    def authenticate(self, username, password):
        with socket.create_connection((self.host, self.port), timeout=4) as raw:
            with self.context.wrap_socket(raw, server_hostname=self.host) as stream:
                return _exchange(stream, username, password)
