"""Read-only planning for an owner-reviewed catalogue and an exact realm profile."""
import argparse
from contextlib import closing
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import manage
import slots
import uo_adapter


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_text(path, limit):
    with path.open("rb") as stream:
        raw = stream.read(limit + 1)
    manage.require(len(raw) <= limit, "file too large")
    return raw.decode("utf-8").replace("\r\n", "\n")


def document(path):
    data = json.loads(read_text(path, 256 * 1024), object_pairs_hook=manage.unique_object)
    manage.require(isinstance(data, dict), "expected a JSON object")
    return data


def pins(values):
    manage.require(isinstance(values, dict) and len(values) <= 128, "expected up to 128 pins")
    for key, value in values.items():
        manage.require(re.fullmatch(r"[a-z][a-z0-9-]{0,63}", key), "invalid plugin ID")
        manage.version(value)
    return values


def resolve(catalog, requested):
    """The profile must name the complete set. Never silently add a package."""
    pins(requested)
    order, visiting, warnings = [], [], []
    selected = {}

    def visit(key):
        if key in visiting:
            raise ValueError("dependency cycle: " + " -> ".join(visiting + [key]))
        if key in selected:
            return
        visiting.append(key)
        versions = catalog.get(key)
        path = " -> ".join(visiting)
        manage.require(isinstance(versions, dict) and requested[key] in versions,
                       f"{path}: unapproved release {requested[key]}")
        row = versions[requested[key]]
        manage.require(isinstance(row, dict) and set(row) == {"file", "sha256", "requires", "optional"},
                       f"{path}: invalid catalogue entry")
        required, optional = pins(row["requires"]), pins(row["optional"])
        manage.require(not (required.keys() & optional.keys()), f"{path}: ambiguous dependency")
        for dep in sorted(required | optional):
            wanted = (required if dep in required else optional)[dep]
            if requested.get(dep) != wanted:
                reason = f"{path} -> {dep}: expected {wanted}, got {requested.get(dep, 'missing')}"
                if dep in required:
                    raise ValueError(reason)
                warnings.append(reason)
            else:
                visit(dep)
        visiting.pop()
        selected[key] = row
        order.append(key)

    for name in sorted(requested):
        visit(name)
    return selected, order, warnings


def load_release(folder, row):
    name = row["file"]
    manage.require(isinstance(name, str) and re.fullmatch(r"[a-zA-Z0-9_-][a-zA-Z0-9_.-]*\.json", name),
                   "expected a local JSON filename")
    path = (folder / name).resolve()
    manage.require(path.parent == folder and path.is_file(), "package outside catalogue or missing")
    text = read_text(path, manage.MAX_BYTES)
    manage.require(digest(text.encode()) == row["sha256"], f"changed package: {name}")
    return manage.parse_package(text)


def read_registry(path):
    if path is None:
        return {}
    with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        db.execute("PRAGMA query_only=ON")
        manage.require(db.execute("PRAGMA application_id").fetchone()[0] == 0x42535031,
                       "expected a dedicated Broken Sky plugin registry")
        return manage.snapshot(db)


def preview(catalog_path, requested, registry=None, expected=None, authority="unreal", adapter=None):
    if authority == "uo":
        manage.require(adapter is not None, "no trusted adapter for this world authority")
    else:
        manage.require(authority == "unreal", "no trusted adapter for this world authority")
    catalog = document(catalog_path)
    rows = read_registry(registry)
    revision = digest(json.dumps([catalog, rows], sort_keys=True).encode())
    manage.require(expected is None or expected == revision, "stale revision, refresh the preview")
    selected, order, warnings = resolve(catalog, requested)
    writers, packages, impacts = {}, {}, {}
    for key in order:
        package = load_release(catalog_path.resolve().parent, selected[key])
        manage.require((package["id"], package["version"]) == (key, requested[key]),
                       f"{key}: package identity mismatch")
        slot = package["slot"]
        meta = slots.effective_metadata(package)
        manage.require(
            slots.authority_allows(meta["authority"], authority),
            f"{key}: slot {slot} is not supported for authority {authority}",
        )
        if slot in writers:
            raise ValueError(f"{slot}: choose between {writers[slot]} and {key}")
        if adapter is not None:
            impacts[key] = adapter.inspect_package(package)
        writers[slot] = key
        packages[key] = package

    changes = []
    for key, (enabled, current, _) in rows.items():
        if enabled and key not in packages:
            changes.append({"id": key, "action": "disable", "from": current["version"]})
    for key, package in packages.items():
        enabled, current, backup = rows.get(key, (False, None, None))
        target = package["version"]
        if current is None:
            action = "install"
        elif current["version"] == target:
            manage.require(current == package, f"{key}: installed content differs at the same version")
            action = None
        elif manage.version(current["version"]) < manage.version(target):
            action = "update"
        else:
            manage.require(backup == package, f"{key}: requested rollback unavailable")
            action = "rollback"
        if action:
            changes.append({"id": key, "action": action, "from": current and current["version"],
                            "to": target})
        if not enabled:
            changes.append({"id": key, "action": "enable"})
    apply_modes = {slots.effective_metadata(p)["apply_mode"] for p in packages.values()}
    if not changes:
        effect = "unchanged"
    elif "restart-required" in apply_modes:
        effect = "restart required"
    else:
        effect = "next host start"
    result = {
        "authority": authority, "revision": revision, "changes": changes,
        "effect": effect, "warnings": warnings, "order": order,
        "resolved": {
            key: {
                "slot": packages[key]["slot"],
                "version": requested[key],
                "sha256": selected[key]["sha256"],
                "apply_mode": slots.effective_metadata(packages[key])["apply_mode"],
                "settings": packages[key]["settings"],
            }
            for key in order
        },
    }
    if impacts:
        result["impact"] = impacts
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalog", type=Path)
    parser.add_argument("profile", type=Path)
    parser.add_argument("--db", type=Path, help="existing registry, otherwise assume empty")
    parser.add_argument("--expected", help="previous catalogue and registry revision")
    parser.add_argument("--authority", choices=("unreal", "uo"), default="unreal")
    parser.add_argument("--uo-adapter", action="store_true",
                        help="enable the read-only Ultimate Odycer world authority adapter")
    parser.add_argument("--uo-creatures", type=Path, default=uo_adapter.DEFAULT_CREATURES_PATH,
                        help="path to creatures.json for UO authority validation")
    args = parser.parse_args()
    try:
        adapter = uo_adapter.UOAdapter(args.uo_creatures) if args.uo_adapter else None
        result = preview(args.catalog, document(args.profile), args.db, args.expected,
                         args.authority, adapter=adapter)
    except (ValueError, OSError, sqlite3.Error, RecursionError) as error:
        print(json.dumps({"blocked": str(error)}), file=sys.stderr)
        return 1
    print(json.dumps(result, indent=2))
    return 0


if __name__ == "__main__":
    sys.exit(main())
