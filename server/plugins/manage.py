"""Offline instance plugin manager. Access is controlled by the host filesystem."""
import argparse
import json
import re
import sqlite3
import sys
from contextlib import closing
from pathlib import Path

# Isolated Python (-I) omits the script directory.
sys.path.insert(0, str(Path(__file__).resolve().parent))
import slots

API = "1.0.0"
MAX_BYTES = 16384
REQUIRED_FIELDS = {"id", "author", "version", "api", "slot", "settings"}
OPTIONAL_FIELDS = {"target", "authority", "apply_mode", "capabilities"}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def version(value):
    require(isinstance(value, str) and re.fullmatch(
        r"(?:0|[1-9][0-9]{0,8})(?:\.(?:0|[1-9][0-9]{0,8})){2}", value
    ), "expected a numeric major.minor.patch version")
    return tuple(map(int, value.split(".")))


def unique_object(pairs):
    result = dict(pairs)
    require(len(result) == len(pairs), "duplicate JSON key")
    return result


def read_package(path):
    with path.open("rb") as stream:
        raw = stream.read(MAX_BYTES + 1)
    require(len(raw) <= MAX_BYTES, "package exceeds 16 KiB")
    return parse_package(raw.decode("utf-8"))


def parse_package(text):
    data = json.loads(text, object_pairs_hook=unique_object)
    require(isinstance(data, dict)
            and REQUIRED_FIELDS.issubset(data)
            and set(data).issubset(REQUIRED_FIELDS | OPTIONAL_FIELDS),
            "missing or unknown manifest fields")
    require(isinstance(data["id"], str) and re.fullmatch(
        r"[a-z][a-z0-9-]{0,63}", data["id"]), "invalid plugin ID")
    author = data["author"]
    require(isinstance(author, str) and author.isprintable()
            and author.strip() and len(author) <= 100, "invalid author")
    version(data["version"])
    bounds = data["api"]
    match = isinstance(bounds, str) and re.fullmatch(r">=([0-9.]+) <([0-9.]+)", bounds)
    require(match, "expected API range >=x.y.z <x.y.z")
    require(version(match[1]) <= version(API) < version(match[2]),
            f"incompatible with plugin API {API}")
    spec = slots.get_slot(data["slot"])
    slots.validate_optional_metadata(data, spec)
    spec["validate"](data["settings"])
    return data


def snapshot(db):
    return {key: (bool(enabled), parse_package(raw), parse_package(old) if old else None)
            for key, enabled, raw, old in db.execute(
                "SELECT id,enabled,current,previous FROM plugins ORDER BY id")}


def apply(db, command, package, plugin_id, *, expected=None, full=False):
    # Serialize read/modify/write across independent operator processes.
    db.execute("BEGIN IMMEDIATE")
    app_id = db.execute("PRAGMA application_id").fetchone()[0]
    if app_id == 0 and not db.execute("SELECT 1 FROM sqlite_master LIMIT 1").fetchone():
        db.execute("PRAGMA application_id=0x42535031")
    else:
        require(app_id == 0x42535031, "expected a dedicated Broken Sky plugin registry")
    db.execute("""CREATE TABLE IF NOT EXISTS plugins (
        id TEXT PRIMARY KEY, slot TEXT NOT NULL, enabled INTEGER NOT NULL DEFAULT 0,
        current TEXT NOT NULL, previous TEXT)""")
    db.execute("""CREATE UNIQUE INDEX IF NOT EXISTS active_slot
                  ON plugins(slot) WHERE enabled = 1""")
    if command == "snapshot":
        return snapshot(db)
    if expected is not None:
        require(snapshot(db) == expected, "Registry changed. Refresh before trying again.")
    if command in ("config", "environment"):
        active = {}
        installed_slots = set()
        for slot, enabled, raw in db.execute("SELECT slot,enabled,current FROM plugins"):
            installed_slots.add(slot)
            if enabled:
                manifest = parse_package(raw)
                active[slot] = {k: manifest[k] for k in ("id", "version", "settings")}
        if command == "environment":
            # Always clear a stale inherited value when a slot is disabled.
            env = {}
            target_slots = list(slots.SLOTS) if full else sorted(installed_slots | {"quest-tracker"})
            for slot in target_slots:
                spec = slots.get_slot(slot)
                # Bundled professions default to on. Clearing their switch would turn
                # a deliberately disabled package back on at the next client launch.
                value = "0" if slot in installed_slots and slot.startswith("profession-") else ""
                if slot in active:
                    value = spec["format_env"](active[slot]["settings"])
                env[spec["env_var"]] = value
            return env
        return {"api": API, "active": active}
    if command == "slots":
        return {
            name: {
                "target": spec["target"],
                "authority": spec["authority"],
                "apply_mode": spec["apply_mode"],
                "capabilities": list(spec["capabilities"]),
                "env_var": spec["env_var"],
            }
            for name, spec in slots.SLOTS.items()
        }
    if command == "list":
        return [{"id": key, "enabled": bool(enabled), "version": json.loads(raw)["version"],
                 "rollback": json.loads(old)["version"] if old else None}
                for key, enabled, raw, old in db.execute(
                    "SELECT id,enabled,current,previous FROM plugins ORDER BY id")]
    if package:
        plugin_id = package["id"]
    row = db.execute("SELECT current,previous FROM plugins WHERE id=?", (plugin_id,)).fetchone()
    if command == "install":
        require(not row, "already installed, use update")
        db.execute("INSERT INTO plugins(id,slot,current) VALUES(?,?,?)",
                   (plugin_id, package["slot"], json.dumps(package)))
    else:
        require(row, "plugin is not installed")
        current = json.loads(row[0])
        if command == "update":
            require(package["slot"] == current["slot"], "cannot change extension point")
            require(version(package["version"]) > version(current["version"]),
                    "update requires a newer version")
            db.execute("UPDATE plugins SET previous=current,current=? WHERE id=?",
                       (json.dumps(package), plugin_id))
        elif command == "rollback":
            require(row[1], "no previous version")
            parse_package(row[1])
            db.execute("UPDATE plugins SET current=previous,previous=NULL WHERE id=?", (plugin_id,))
        elif command in ("enable", "disable"):
            if command == "enable":
                parse_package(row[0])
                conflict = db.execute("SELECT id FROM plugins WHERE enabled=1 AND slot=? AND id<>?",
                                      (current["slot"], plugin_id)).fetchone()
                if conflict:
                    raise ValueError(f"disable {conflict[0]} first")
            db.execute("UPDATE plugins SET enabled=? WHERE id=?", (command == "enable", plugin_id))
        elif command == "uninstall":
            db.execute("DELETE FROM plugins WHERE id=?", (plugin_id,))
    return {"action": command, "id": plugin_id}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--db", type=Path, required=True, help="private plugin registry for one instance")
    commands = parser.add_subparsers(dest="command", required=True)
    for name in ("install", "update"):
        commands.add_parser(name).add_argument("package", type=Path)
    for name in ("enable", "disable", "rollback", "uninstall"):
        commands.add_parser(name).add_argument("plugin_id")
    for name in ("list", "config", "slots"):
        commands.add_parser(name)
    env_parser = commands.add_parser("environment")
    env_parser.add_argument("--full", action="store_true",
                            help="emit environment keys for all known addon slots")
    args = parser.parse_args(argv)
    try:
        package = read_package(args.package) if hasattr(args, "package") else None
        with closing(sqlite3.connect(args.db)) as db, db:
            result = apply(db, args.command, package, getattr(args, "plugin_id", None),
                           full=getattr(args, "full", False))
        print(json.dumps(result, sort_keys=True))
    except (OSError, sqlite3.Error, ValueError, RecursionError) as error:
        print(f"plugin manager: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
