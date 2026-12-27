"""In-memory renewal for the single-worker Zig endurance client."""
import time

from odycer.world import ProtocolError, World


class LongSession(World):
    # The current LoginServer access token lasts one hour. Leave room for
    # staggered admission, network delays and the final world logout.
    renewal_interval = 40 * 60

    def __init__(self, stream):
        super().__init__(stream)
        self._access = None
        self._renew_at = None
        self.renewals = 0

    def send(self, opcode, data=b""):
        # World.connect sends the length-prefixed admission proof once.
        # Only the endurance client keeps it for the authenticated 15/16 flow.
        if opcode == 13:
            if len(data) <= 2 or int.from_bytes(data[:2], "big") != len(data) - 2:
                raise ProtocolError("Invalid admission proof")
            self._access = data[2:]
            self._renew_at = time.monotonic() + self.renewal_interval
        super().send(opcode, data)

    def renew_if_due(self):
        if not self._admitted or not self._access:
            raise ProtocolError("No renewable game session")
        if time.monotonic() < self._renew_at:
            return
        try:
            self.send(15, self._access)
            reply = self.receive(16, 5)
            if len(reply) < 2 or reply[0] != 1 or reply[1:] == self._access:
                raise ProtocolError("Session renewal refused")
            self._access = reply[1:]
            self._renew_at = time.monotonic() + self.renewal_interval
            self.renewals += 1
        except Exception:
            # The server may have revoked the old token before transport failed.
            self._access = None
            raise

    def close(self):
        self._access = None
        super().close()
