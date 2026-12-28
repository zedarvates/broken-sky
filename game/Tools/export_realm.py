"""Export a new, isolated Broken Sky profile including the F1 realm template."""
import argparse
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "server"))
from odycer.catalog import DATA, export, read_catalog
from plugins import preview


def housing_template():
    """Resolve the same pinned standalone release as the offline add-on manager."""
    folder = ROOT / "server/plugins"
    pins = preview.document(folder / "profile_housing.json")
    selected, order, warnings = preview.resolve(preview.document(folder / "catalog.json"), pins)
    if order != ["housing"] or warnings:
        raise ValueError("Housing must be standalone")
    package = preview.load_release(folder, selected["housing"])
    if package["id"] != "housing" or package["version"] != pins["housing"]:
        raise ValueError("Unexpected Housing release")
    return (json.dumps(package, ensure_ascii=False, indent=2) + "\n").encode()


def export_realm(target):
    raw = (DATA / "realm_rules.json").read_bytes()
    rules = json.loads(raw)
    ids = [row["id"] for group in rules["groups"] for row in group["rules"]]
    if rules["version"] != 1 or len(ids) != len(set(ids)) or set(ids) != set(rules["values"]):
        raise ValueError("Invalid realm rule template")
    housing = housing_template()
    export(read_catalog(), target, kits=True, creatures=True, shop=True)
    path = target / "templates/broken_sky/rules.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as dest:
        dest.write(raw)
    with path.with_name("housing.json").open("xb") as dest:
        dest.write(housing)
    return path


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    print(export_realm(parser.parse_args().output))
