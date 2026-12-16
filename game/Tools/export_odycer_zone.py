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
    elif region != "welcome":
        raise ValueError("Unknown BS_ZONE_REGION")
    low = [math.floor((min(axis) - zero) / STEP) - PAD for axis, zero in zip(zip(*bounds), origin)]
    high = [math.ceil((max(axis) - zero) / STEP) + PAD for axis, zero in zip(zip(*bounds), origin)]
    width, height = (b - a + 1 for a, b in zip(low, high))
    if width * height > 250000:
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
        for i in range(width):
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
    data = dict(version=1, map=MAP, sha256=digest, anchors=anchors, step=STEP, low=low,
                width=width, height=height, floors=floors, edges=edges)
    with target.open("x", encoding="utf-8") as file:
        json.dump(data, file, allow_nan=False, separators=(",", ":"))
    print("ZONE_BAKED", digest, width, height, floors.count(None))


if __name__ == "__main__":
    bake()
