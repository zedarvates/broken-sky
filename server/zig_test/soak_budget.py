"""Pace the WAN endurance clients without replaying missed move slots."""
from math import ceil

PERIOD = 0.250


def next_move_at(start, client, count, sent, received):
    """Space players over a period, retaining the original four moves/s target."""
    if not 0 <= client < count or received < sent:
        raise ValueError("invalid actor or clock")
    phase = start + PERIOD * client / count
    # A slow round trip must not produce an immediate second command.
    earliest = max(sent + 0.150, received + 0.100)
    return phase + max(0, ceil((earliest - phase) / PERIOD)) * PERIOD
