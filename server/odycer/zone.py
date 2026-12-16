"""Offline checks for a UE capsule bake. No client-side position authority."""
import argparse
from collections import deque
import hashlib
import json
import math
from pathlib import Path

from .catalog import DATA, read_catalog

MAP = "/Game/BrokenSky/Maps/L_Zone"


def validate(doc, anchors, digest):
    if (doc["map"] != MAP or doc["sha256"] != digest or doc["anchors"] != anchors
            or type(doc["version"]) is not int or doc["version"] != 1
            or type(doc["step"]) is not int or doc["step"] != 50):
        raise ValueError("Wrong map, catalog or grid version")
    w, h = doc["width"], doc["height"]
    left, top = doc["low"]
    if (any(type(n) is not int for n in (left, top, w, h))
            or min(w, h) < 2 or w * h > 250000):
        raise ValueError("Invalid grid")
    floors, edges = doc["floors"], doc["edges"]
    if len(floors) != w*h or len(edges) != w*h:
        raise ValueError("Grid length mismatch")
    for i, (floor, mask) in enumerate(zip(floors, edges)):
        if floor is not None and (type(floor) is not int or abs(floor) > 100000):
            raise ValueError("Invalid floor")
        if type(mask) is not int or not 0 <= mask <= 3:
            raise ValueError("Invalid edge mask")
        for bit, offset, inside in ((1, 1, i % w), (2, w, i >= w)):
            if mask & bit and (not inside or floor is None or floors[i-offset] is None
                               or abs(floor - floors[i-offset]) > 45):
                raise ValueError("Edge without walkable support")
    if None not in floors:
        raise ValueError("No blocked cells in Dawnglade. Check static mesh compilation")
    if not (0 <= -left < w and 0 <= -top < h):
        raise ValueError("Origin outside grid")
    start = -top*w - left
    if floors[start] is None:
        raise ValueError("Blocked origin")
    (x, y), (mx, my) = anchors
    tx, tz = mx - x, my - y
    if not (left*50 <= tx <= (left+w-1)*50 and top*50 <= tz <= (top+h-1)*50):
        raise ValueError("Destination outside grid")
    queue = deque([start])
    parent = {start: None}
    while queue:
        i = queue.popleft()
        if math.hypot((left+i%w)*50-tx, (top+i//w)*50-tz) <= 200:
            route = []
            while i is not None:
                route.append(((left+i%w)/2, (floors[i]-floors[start])/100, (top+i//w)/2))
                i = parent[i]
            return route[::-1]
        for j, mask in ((i-1, edges[i] & 1), (i-w, edges[i] & 2),
                        (i+1, i%w < w-1 and edges[i+1] & 1),
                        (i+w, i+w < w*h and edges[i+w] & 2)):
            if mask and j not in parent:
                parent[j] = i
                queue.append(j)
    raise ValueError("No supported walking route from Hegga to Maera")


def audit(path, directions=None):
    if path.stat().st_size > 4_000_000:
        raise ValueError("Oversized zone")
    doc = json.loads(path.read_bytes())
    spots = read_catalog()["npc_spots"]
    anchors = [spots[k]["cm"] for k in ("npc_hegga", "npc_maera")]
    with (DATA.parent / "Maps/L_Zone.umap").open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    route = validate(doc, anchors, digest)
    if directions is not None:
        axes = {(.5, 0): "E", (-.5, 0): "W", (0, .5): "S", (0, -.5): "N"}
        steps = "".join(axes[(b[0]-a[0], b[2]-a[2])] for a, b in zip(route, route[1:]))
        if not 0 < len(steps) <= 4096:
            raise ValueError("Route exceeds the Unreal probe limit")
        with directions.open("x", encoding="ascii") as output:
            output.write(steps)
    return dict(map_sha256=digest, cells=len(doc["floors"]), blocked=doc["floors"].count(None),
                steps=len(route)-1, start=route[0], end=route[-1])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("grid", type=Path)
    parser.add_argument("--directions", type=Path, help="Write cardinal inputs for the Unreal probe")
    args = parser.parse_args()
    print(json.dumps(audit(args.grid, args.directions)))
