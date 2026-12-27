"""Export a new, isolated Broken Sky profile including the F1 realm template."""
import argparse
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "server"))
from odycer.catalog import DATA, export, read_catalog


def export_realm(target):
    raw = (DATA / "realm_rules.json").read_bytes()
    rules = json.loads(raw)
    ids = [row["id"] for group in rules["groups"] for row in group["rules"]]
    if rules["version"] != 1 or len(ids) != len(set(ids)) or set(ids) != set(rules["values"]):
        raise ValueError("Invalid realm rule template")
    export(read_catalog(), target, kits=True, creatures=True, shop=True)
    path = target / "templates/broken_sky/rules.json"
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as dest:
        dest.write(raw)
    return path


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True)
    print(export_realm(parser.parse_args().output))
