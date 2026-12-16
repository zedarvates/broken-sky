"""Verified TLS transport to the Ultimate Odycer Zig LoginServer."""
import os
import socket
import ssl
import struct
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
        raise OSError("Invalid LoginServer frame")
    return _read(stream, length - 2, deadline)


def _exchange(stream, username, password):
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
    # The game's session is independent. Never persist or forward the UO JWT.
    return player


class Provider:
    def __init__(self):
        self.host = os.environ["BS_ODYCER_HOST"]
        self.port = int(os.environ["BS_ODYCER_PORT"])
        self.issuer = os.environ["BS_ODYCER_ISSUER"]
        if not self.issuer.isascii() or not self.issuer.isalnum() or not 1 <= self.port <= 65535:
            raise ValueError("Invalid Ultimate Odycer configuration")
        self.context = ssl.create_default_context(cafile=os.getenv("BS_ODYCER_CA") or None)

    def authenticate(self, username, password):
        with socket.create_connection((self.host, self.port), timeout=4) as raw:
            with self.context.wrap_socket(raw, server_hostname=self.host) as stream:
                return _exchange(stream, username, password)
