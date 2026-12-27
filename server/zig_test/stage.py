"""Stage a disposable Broken Sky West Field fixture for the native Zig servers."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct



def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")


def terrain(zone, target):
    """The legacy loader needs 100 m chunks. Authoritative collision uses the UE bake."""
    if zone["map"] != "/Game/BrokenSky/Maps/L_Zone" or zone["step"] != 50:
        raise ValueError("Expected a West Field 50 cm grid")
    width, height = zone["width"], zone["height"]
    if min(width, height) < 2 or not len(zone["floors"]) == width * height <= 250000:
        raise ValueError("Bad grid dimensions")
    left, top = zone["low"]
    if not (0 <= -left < width and 0 <= -top < height):
        raise ValueError("Origin outside grid")
    origin = zone["floors"][-top * width - left]
    if origin is None:
        raise ValueError("Blocked origin")
    chunks = {}
    for index, floor in enumerate(zone["floors"]):
        if floor is not None:
            if type(floor) is not int or abs(floor) > 100000:
                raise ValueError("Bad floor sample")
            row, col = divmod(index, width)
            x, z = left + col, top + row
            key = x // 200, z // 200
            # A legacy chunk is flat. Anchor each one at its walkable sample
            # nearest the spawn, in the same relative frame as Grid.relative.
            point = (x*x + z*z, floor - origin)
            if key not in chunks or point < chunks[key]:
                chunks[key] = point
    if (0, 0) not in chunks:
        raise ValueError("Missing origin chunk")
    target.mkdir()
    with (target / "world_data.bin").open("xb") as world:
        for (x, z), (_, relative_cm) in sorted(chunks.items()):
            height_m = relative_cm / 100
            world.write(struct.pack("<iifffB", x, z, height_m, 0., 0., 0))
    # Legacy spawns must not duplicate Broken Sky actors or add generic resources.
    for name in ("spawns.bin", "resources.bin"):
        (target / name).write_bytes(struct.pack("<I", 0))
    return len(chunks)


def refresh_registry(destination):
    """Match Zig Server V2's generate_asset_registry.py for the staged templates."""
    path = destination / "asset_registry.json"
    registry = read(path)
    assets = {k: v for k, v in registry["assets"].items() if k.startswith("Assets/")}
    for file in (destination / "templates").rglob("*.json"):
        relative = file.relative_to(destination)
        if any(part.startswith(".") or part in ("__pycache__", "_versions") for part in relative.parts[:-1]):
            continue
        assets[relative.as_posix()] = hashlib.sha256(file.read_bytes()).hexdigest()
    digest = hashlib.sha256()
    for name, value in sorted(assets.items()):
        digest.update(f"{name}:{value}".encode())
    registry.update(timestamp=0, manifest_hash=digest.hexdigest(), assets=dict(sorted(assets.items())))
    write(path, registry)
    return registry["manifest_hash"]


def stage(source, destination, factions=None):
    source = source.resolve(strict=True)
    destination = destination.resolve()
    if destination.is_relative_to(source):
        raise ValueError("Keep the disposable runtime outside the source")
    addon = read(source / "templates/game_addons/sky_west.json")
    zone = source / "broken_sky_zone.json"
    if addon["game"] != "broken_sky" or hashlib.sha256(zone.read_bytes()).hexdigest() != addon["terrain_sha256"]:
        raise ValueError("West Field terrain digest mismatch")
    welcome = read(source / "broken_sky.json")["quest"]
    if welcome != "bs_q_the_reeves_welcome" or not (source / "templates/quests" / (welcome + ".json")).is_file():
        raise ValueError("Missing welcome quest")
    destination.mkdir(parents=True, exist_ok=False)
    for subdir in ("templates", "config", "data", "certs", "logs"):
        (destination / subdir).mkdir()
    for folder in ("config", "data", "templates", "."):
        paths = source.glob("*.json") if folder == "." else (source / folder).rglob("*.json")
        for path in paths:
            if path.resolve() != path or not path.is_file():
                raise ValueError("Linked fixture path")
            rel = path.relative_to(source)
            if folder == "." and not (path.name.startswith("broken_sky") or path.name == "asset_registry.json"):
                continue
            if rel == Path("config/databases.json"):
                continue
            # Shared bootstrap also requires its Marais quest chain. Exclude only
            # documents whose reward or objective is unsupported by this release.
            if rel.parts[:2] == ("templates", "quests") and path.stem in {
                "summoner_training_quest", "temporal_mysteries_awakening", "temporal_paradox_investigation",
            }:
                continue
            if rel.as_posix() in ("templates/item/sets.json", "templates/item/wings.json"):
                # Older bundles duplicated these arrays in the single-item directory.
                if read(path) != read(source / "templates/item_catalogs" / path.name):
                    raise ValueError("Conflicting copies of item catalog")
                continue
            new = destination / rel
            new.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(path, new)
    catalog = destination / "templates/guilds/broken_sky_factions.json"
    if not catalog.exists():
        if not factions or not factions.is_file() or factions.is_symlink():
            raise ValueError("Supply the matching Zig broken_sky_factions.json")
        catalog.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(factions, catalog)
    if not isinstance(read(catalog), list) or not read(catalog):
        raise ValueError("Expected a non-empty Broken Sky faction catalog")
    # This profile runs one private PostgreSQL database, no multi-DB proxy.
    write(destination / "config/databases.json", {"clusters": {}})
    planet = destination / "templates/planets/sosaria.json"
    config = read(planet)
    if config.get("weather_profile") == "temperate_terrestrial":
        config["weather_profile"] = "clear"
        write(planet, config)
    tiles = destination / "tiles"
    count = terrain(read(zone), tiles)
    manifest = refresh_registry(destination)
    return dict(tiles=str(tiles), chunks=count, zone=addon["terrain_sha256"], quest=welcome,
                manifest=manifest, factions=hashlib.sha256(catalog.read_bytes()).hexdigest(),
                redis_host="", chat_host="")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--factions", type=Path, help="Official catalog for older fixture bundles")
    args = parser.parse_args()
    print(json.dumps(stage(args.source, args.destination, args.factions)))
