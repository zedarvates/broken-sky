"""Offline checks for a UE capsule bake. No client-side position authority."""
import argparse
from collections import deque
import hashlib
import json
import math
from pathlib import Path

from .catalog import DATA, read_catalog

MAP = "/Game/BrokenSky/Maps/L_Zone"


def validate(doc, anchors, digest, *, via=None, hewnwood=False):
    if (doc["map"] != MAP or doc["sha256"] != digest or doc["anchors"] != anchors
            or type(doc["version"]) is not int or doc["version"] != (2 if hewnwood else 1)
            or type(doc["step"]) is not int or doc["step"] != 50):
        raise ValueError("Wrong map, catalog or grid version")
    w, h = doc["width"], doc["height"]
    left, top = doc["low"]
    if (any(type(n) is not int for n in (left, top, w, h))
            or min(w, h) < 2 or w * h > (3500000 if hewnwood else 250000)):
        raise ValueError("Invalid grid")
    if hewnwood and max(-left, -top, left+w-1, top+h-1) > 1990:
        raise ValueError("Hewnwood crosses the shard boundary")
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
    route = []
    current = start
    if via is not None:
        vx, vz = via
        if not all(type(v) in (float, int) and math.isfinite(v) for v in via):
            raise ValueError("Invalid waypoint")
        route = _segment(doc, current, vx-x, vz-y, 50)
        current = route[-1]
        route.pop()
    route.extend(_segment(doc, current, tx, tz, 200))
    return [((left+i%w)/2, (floors[i]-floors[start])/100, (top+i//w)/2) for i in route]


def _segment(doc, start, tx, tz, radius):
    w, h = doc["width"], doc["height"]
    left, top = doc["low"]
    edges = doc["edges"]
    if not (left*50 <= tx <= (left+w-1)*50 and top*50 <= tz <= (top+h-1)*50):
        raise ValueError("Route target outside grid")
    queue = deque([start])
    parent = {start: None}
    while queue:
        i = queue.popleft()
        if math.hypot((left+i%w)*50-tx, (top+i//w)*50-tz) <= radius:
            route = []
            while i is not None:
                route.append(i)
                i = parent[i]
            return route[::-1]
        for j, mask in ((i-1, edges[i] & 1), (i-w, edges[i] & 2),
                        (i+1, i%w < w-1 and edges[i+1] & 1),
                        (i+w, i+w < w*h and edges[i+w] & 2)):
            if mask and j not in parent:
                parent[j] = i
                queue.append(j)
    raise ValueError("No supported walking route to target")


def market_route(doc, route, vendor_cm):
    """Continue from the quest stop to the customer side of Alder's counter."""
    ox, oz = doc["anchors"][0]
    vx, vz = vendor_cm
    if not all(type(v) in (float, int) and math.isfinite(v) for v in vendor_cm):
        raise ValueError("Invalid vendor position")
    col = math.floor((vx - ox) / 50 + .5)
    row = math.floor((vz - oz) / 50 + .5)
    left, top = doc["low"]
    w, h = doc["width"], doc["height"]
    if not (left <= col < left+w and top <= row and row+3 < top+h):
        raise ValueError("Market outside grid")
    counter = (row-top)*w + col-left
    if not all(doc["edges"][counter+i*w] & 2 for i in (1, 2, 3)):
        raise ValueError("Blocked market counter")
    x, _, z = route[-1]
    start = (round(2*z)-top)*w + round(2*x)-left
    cells = _segment(doc, start, col*50, (row+3)*50, 0)
    if len(cells) < 2:
        raise ValueError("Missing market leg")
    base = doc["floors"][-top*w-left]
    return route + [((left+i%w)/2, (doc["floors"][i]-base)/100, (top+i//w)/2)
                    for i in cells[1:]]


def audit(path, directions=None, *, west_field=False, shop=False):
    if shop and not west_field:
        raise ValueError("The shop route requires West Field")
    if path.stat().st_size > 4_000_000:
        raise ValueError("Oversized zone")
    doc = json.loads(path.read_bytes())
    catalog = read_catalog()
    spots = catalog["npc_spots"]
    anchors = [spots[k]["cm"] for k in ("npc_hegga", "npc_maera")]
    with (DATA.parent / "Maps/L_Zone.umap").open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    via = None
    if west_field:
        via, = [s["cm"] for s in catalog["creatures"]["cr_driftstone"]["spawns"]
                if s["place"] == "pl_west_field"]
    route = validate(doc, anchors, digest, via=via)
    quest_stop = len(route)-1
    if shop:
        route = market_route(doc, route, spots["npc_alder"]["cm"])
    if directions is not None:
        axes = {(.5, 0): "E", (-.5, 0): "W", (0, .5): "S", (0, -.5): "N"}
        steps = "".join(axes[(b[0]-a[0], b[2]-a[2])] for a, b in zip(route, route[1:]))
        if shop:
            steps = steps[:quest_stop] + "|" + steps[quest_stop:]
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
    parser.add_argument("--west-field", action="store_true", help="Visit the Driftstone camp en route to Maera")
    parser.add_argument("--shop", action="store_true", help="Continue from Maera to Alder after turn-in")
    args = parser.parse_args()
    if args.shop and not args.west_field:
        parser.error("--shop requires --west-field")
    print(json.dumps(audit(args.grid, args.directions, west_field=args.west_field, shop=args.shop)))
