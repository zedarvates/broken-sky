"""Verify the private Hewnwood terrain and write cardinal inputs, never positions."""

import argparse
import hashlib
import json
import math
from pathlib import Path
import time

from .catalog import DATA
from .zone import _segment, validate


def directions(grid, anchors, digest, destination):
    validate(grid, anchors, digest, hewnwood=True)
    left, top = grid["low"]
    width = grid["width"]
    x, y = (target - origin for target, origin in zip(destination, anchors[0]))
    x, y = (50 * math.floor(v / 50 + .5) for v in (x, y))
    cells = _segment(grid, -top * width - left, x, y, 0)
    axes = {1: "E", -1: "W", width: "S", -width: "N"}
    return "".join(axes[b-a] for a, b in zip(cells, cells[1:]))


def audit(path, output=None):
    if path.stat().st_size > 26_000_000:
        raise ValueError("Oversized zone")
    raw = path.read_bytes()
    grid = json.loads(raw)
    with (DATA.parent / "Maps/L_Zone.umap").open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    spots = json.loads((DATA / "npc_spots.json").read_text(encoding="utf-8-sig"))["spots"]
    anchors = [next(s["cm"] for s in spots if s["id"] == k) for k in ("npc_hegga", "npc_maera")]
    roads = json.loads((DATA / "zone_plan.json").read_text(encoding="utf-8-sig"))["splines"]
    target = roads["hamlet_hewnwood_path"]["cm"][-1]
    steps = directions(grid, anchors, digest, target)
    if not 0 < len(steps) <= 8192:
        raise ValueError("Invalid probe length")
    if output is not None:
        with output.open("x", encoding="ascii") as f:
            f.write(steps)
    return dict(zone=hashlib.sha256(raw).hexdigest(), map_sha256=digest, steps=len(steps),
                supported=sum(h is not None for h in grid["floors"]), target_cm=target)


def walk_pair(grid, steps, initial, send, record):
    """Run two fresh test sessions. send(player, dx, dz) returns the gateway snapshot.

    The follower stays one cell back so swapping or echoing self positions fails.
    No teleport, timing overrides, or client-supplied terrain data on the wire.
    """
    actors = [v["actor"] for v in initial]
    if len(actors) != 2 or actors[0] == actors[1] or not steps:
        raise ValueError("Expected two distinct actors and a nonempty route")
    if any(math.dist(v["position"], (0, 0, 0)) > .01 for v in initial):
        raise ValueError("Use fresh heroes at Hegga")
    left, top = grid["low"]
    width = grid["width"]
    floors = grid["floors"]
    origin = floors[-top*width-left]
    views = list(initial)
    ready = [0., 0.]

    def update(n, dx, dz):
        time.sleep(max(0, ready[n] - time.monotonic()))
        view = send(n, dx, dz)
        ready[n] = time.monotonic() + .105
        if view["actor"] != actors[n] or view["blocked"]:
            raise RuntimeError(f"Unexpected actor or blocked movement for player {n}")
        views[n] = view

    def observe(k):
        for _ in range(10):
            for n in (0, 1):
                update(n, 0, 0)
            if all(any(peer["actor"] == actors[1-n] and
                       math.dist(peer["position"], views[1-n]["position"]) < .02
                       for peer in views[n]["peers"]) for n in (0, 1)):
                record(dict(step=k, positions=[v["position"] for v in views],
                            observations=[v["peers"] for v in views]))
                return
        raise RuntimeError(f"No reciprocal positions at step {k}")

    observe(0)
    axes = {"E": (1, 0), "W": (-1, 0), "S": (0, 1), "N": (0, -1)}
    col = row = 0
    for k, direction in enumerate(steps, 1):
        dx, dz = axes[direction]
        col += dx
        row += dz
        floor = floors[(row-top)*width+col-left]
        target = (col/2, (floor-origin)/100, row/2)
        for n in (0, 1):
            if n == 1 and k == 1:
                update(n, 0, 0)
                continue
            update(n, *axes[steps[k-1-n]])
            expected = target if n == 0 else previous
            if math.dist(views[n]["position"], expected) > .025:
                raise RuntimeError(f"Player {n}, step {k}: {views[n]['position']} != {expected}")
        previous = target
        if k % 250 == 0 or k == len(steps):
            observe(k)
    return views


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("grid", type=Path)
    parser.add_argument("--directions", type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.grid, args.directions)))
