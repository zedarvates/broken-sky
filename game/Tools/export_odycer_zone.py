"""Run inside UE 5.9 with -run=pythonscript. Never save the loaded map."""
import hashlib
import json
import math
import os
from pathlib import Path

import unreal as ue

MAP = "/Game/BrokenSky/Maps/L_Zone"
STEP = 50
PAD = 32
RADIUS, HALF = 38, 92  # BSHeroCharacter, centimetres
SLOPE = math.cos(math.radians(50))
V = ue.Vector
DEBUG = ue.DrawDebugTrace.NONE


def floor_at(world, x, y):
    # Find terrain even below trees or roofs. Include every blocker again
    # when sweeping the actual player capsule from one step above terrain.
    ignore = []
    for _ in range(12):
        hit = ue.SystemLibrary.line_trace_single_by_profile(
            world, V(x, y, 100000), V(x, y, -100000), "Pawn", False, ignore, DEBUG, True)
        if not hit:
            return None
        row = hit.to_tuple()
        actor = row[9]
        if not actor or actor in ignore:
            return None
        if isinstance(actor, ue.LandscapeProxy):
            ground = row[5].z
            break
        ignore.append(actor)
    else:
        return None
    hit = sweep(world, V(x, y, ground + HALF + 46), V(x, y, ground + HALF - 5))
    if not hit:
        return None
    row = hit.to_tuple()
    if not row[0] or row[1] or row[7].z < SLOPE:
        return None
    return round(row[4].z - HALF)


def sweep(world, start, end):
    return ue.SystemLibrary.capsule_trace_single_by_profile(
        world, start, end, RADIUS, HALF, "Pawn", False, [], DEBUG, True)


def hewnwood_cells(data, anchors):
    """Measure the welcome area, the Riftway to the fork and the hamlet.

    A corridor selects *where to sweep*, never which cells can be walked.
    Keep the original 50 cm lattice so shared edges need no interpolation.
    """
    roads = json.loads((data / "zone_plan.json").read_text(encoding="utf-8-sig"))["splines"]
    path = roads["hamlet_hewnwood_path"]["cm"]
    # The official junction lies beyond the server's 1 km eastern boundary.
    # Sweep the meadow from the preceding bend to the first in-bounds trail
    # point. Do not export cells at the shard boundary or beyond it.
    max_column = 99500 // STEP
    east = anchors[0][0] + max_column * STEP
    trunk = [p for p in roads["riftway"]["cm"] if p[0] <= east]
    trail = [p for p in path if p[0] <= east]
    route = [anchors[1], *trunk, *trail, *roads["hamlet_hewnwood_lane"]["cm"]]
    ox, oy = anchors[0]
    rows = {}

    def cover(x, y, radius):
        i, j = round((x-ox)/STEP), round((y-oy)/STEP)
        for r in range(j-radius, j+radius+1):
            rows.setdefault(r, set()).update(range(i-radius, min(i+radius, max_column)+1))

    # Preserve the entire Hegga/Maera rectangle, including detours through town.
    dx, dy = anchors[1][0]-ox, anchors[1][1]-oy
    for r in range(math.floor(dy/STEP)-PAD, PAD+1):
        rows[r] = set(range(-PAD, math.ceil(dx/STEP)+PAD+1))
    for (x, y), (u, v) in zip(route, route[1:]):
        count = max(1, math.ceil(math.hypot(u-x, v-y) / 300))
        for n in range(count+1):
            cover(x+(u-x)*n/count, y+(v-y)*n/count, 24)
    cover(*path[-1], 120)
    low = [min(min(row) for row in rows.values()), min(rows)]
    high = [max(max(row) for row in rows.values()), max(rows)]
    return low, high, rows


def bake():
    target = Path(os.environ["BS_ZONE_OUT"])
    if not target.is_absolute() or target.exists():
        raise ValueError("Choose an unused absolute output path")
    base = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_content_dir())) / "BrokenSky"
    spots = json.loads((base / "Data/npc_spots.json").read_text(encoding="utf-8-sig"))["spots"]
    anchors = [next(s["cm"] for s in spots if s["id"] == key)
               for key in ("npc_hegga", "npc_maera")]
    origin = anchors[0]
    bounds = list(anchors)
    region = os.environ.get("BS_ZONE_REGION", "welcome")
    if region == "west-field":
        rows = json.loads((base / "Data/creatures.json").read_text(encoding="utf-8-sig"))["creatures"]
        camp, = [spawn for row in rows if row["id"] == "cr_driftstone"
                 for spawn in row["spawns"] if spawn["place"] == "pl_west_field"]
        bounds.append(camp["cm"])
    elif region not in ("welcome", "hewnwood"):
        raise ValueError("Unknown BS_ZONE_REGION")
    low = [math.floor((min(axis) - zero) / STEP) - PAD for axis, zero in zip(zip(*bounds), origin)]
    high = [math.ceil((max(axis) - zero) / STEP) + PAD for axis, zero in zip(zip(*bounds), origin)]
    rows = None
    if region == "hewnwood":
        low, high, rows = hewnwood_cells(base / "Data", anchors)
    width, height = (b - a + 1 for a, b in zip(low, high))
    if width * height > (3500000 if rows else 250000):
        raise ValueError("Split the region before baking")
    world = ue.EditorLoadingAndSavingUtils.load_map(MAP)
    if not world or world.get_path_name() != MAP + ".L_Zone":
        raise RuntimeError("Unexpected editor world")
    # Static meshes can still be compiling after load_map returns.
    ue.SystemLibrary.execute_console_command(world, "Editor.AsyncStaticMeshCompilationFinishAll")
    print("ZONE_SWEEP_BEGIN")
    floors, edges = [], []
    for j in range(height):
        y = origin[1] + (low[1] + j) * STEP
        columns = rows.get(low[1]+j, ()) if rows else None
        for i in range(width):
            if columns is not None and low[0]+i not in columns:
                floors.append(None)
                edges.append(0)
                continue
            x = origin[0] + (low[0] + i) * STEP
            h = floor_at(world, x, y)
            mask = 0
            if h is not None:
                for bit, offset, dx, dy in ((1, 1, STEP, 0), (2, width, 0, STEP)):
                    if (dx and not i) or (dy and not j):
                        continue
                    prev = floors[-offset]
                    if prev is None or abs(prev - h) > 45:
                        continue
                    if not sweep(world, V(x, y, h + HALF + 3),
                                 V(x - dx, y - dy, prev + HALF + 3)):
                        mask |= bit
            edges.append(mask)
            floors.append(h)
    with (base / "Maps/L_Zone.umap").open("rb") as f:
        digest = hashlib.file_digest(f, "sha256").hexdigest()
    data = dict(version=2 if rows else 1, map=MAP, sha256=digest, anchors=anchors, step=STEP, low=low,
                width=width, height=height, floors=floors, edges=edges)
    with target.open("x", encoding="utf-8") as file:
        json.dump(data, file, allow_nan=False, separators=(",", ":"))
    print("ZONE_BAKED", digest, width, height, floors.count(None))


if __name__ == "__main__":
    bake()
