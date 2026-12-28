"""Audit authored Broken Sky data and export an isolated UO welcome quest fixture."""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import re

DATA = Path(__file__).resolve().parents[2] / "game/Content/BrokenSky/Data"
WELCOME = "q_the_reeves_welcome"
NETWORK_ID = 710001
FIRST_VICTORY = "bs_q_first_driftstone"


def read_catalog(root=DATA):
    catalog = {}
    for kind in ("classes", "races", "items", "creatures", "npcs", "npc_spots", "quests"):
        source = json.loads((root / (kind + ".json")).read_text(encoding="utf-8-sig"))
        rows = source["spots" if kind == "npc_spots" else kind]
        table = {}
        for row in rows:
            key = row["id"]
            if kind == "npc_spots" and key in table and row.get("also") is True:
                table[key].setdefault("additional", []).append(row)
                continue
            if not re.fullmatch(r"[a-z0-9_]+", key) or key in table:
                raise ValueError(f"Invalid or duplicate {kind} ID {key}")
            table[key] = row
        catalog[kind] = table
    return catalog


def audit(catalog):
    quests = catalog["quests"]
    objectives = Counter(obj["type"] for quest in quests.values()
                         for step in quest["steps"] for obj in step["objectives"])
    return {"counts": {kind: len(table) for kind, table in catalog.items()},
            "placements": sum(1 + len(r.get("additional", [])) for r in catalog["npc_spots"].values()),
            "objective_types": dict(sorted(objectives.items())),
            "without_spot": sorted(catalog["npcs"].keys() - catalog["npc_spots"].keys()),
            "unconverted_quests": sorted(quests.keys() - {WELCOME})}


def integer(value, minimum=0):
    if type(value) is not int or not minimum <= value <= 0xffffffff:
        raise ValueError("Invalid authored quantity")
    return value


def welcome(catalog):
    """Emit only the representable first talk step. Reject changed semantics."""
    quest = catalog["quests"][WELCOME]
    step, = quest["steps"]
    objective, = step["objectives"]
    giver, recipient = quest["giver"], quest["turn_in"]
    if (giver != "npc_hegga" or recipient != "npc_maera" or quest["prerequisites"]
            or objective["type"] != "talk" or objective["target"] != {"kind": "npc", "id": recipient}
            or integer(objective["count"], 1) != 1):
        raise ValueError("The opening quest requires a new mapping")
    docs = {}
    origin_x, origin_y = catalog["npc_spots"][giver]["cm"]
    positions = {}
    for key in (giver, recipient):
        npc = catalog["npcs"][key]
        x, y = catalog["npc_spots"][key]["cm"]
        if not all(type(v) in (float, int) and math.isfinite(v) for v in (x, y)):
            raise ValueError("Invalid NPC point")
        uid = "bs_" + key
        positions[uid] = {"x": (x-origin_x)/100, "z": (y-origin_y)/100}
        docs[f"templates/npcs/{uid}.json"] = dict(id=uid, name=npc["name"],
            description=npc["title"], category="citizen", npc_type="citizen")
    reward = quest["rewards"]
    if set(reward) != {"xp", "silver", "items"}:
        raise ValueError("Unmapped reward")
    items = []
    for entry in reward["items"]:
        key = entry["item"]
        row = catalog["items"][key]
        uid = "bs_" + key
        path = f"templates/item/{uid}.json"
        if path in docs:
            raise ValueError("Duplicate reward")
        docs[path] = dict(id=uid, name=row["name"], description=row["description"],
                          category={"food": "consumable", "accessory": "armor"}[row["kind"]],
                          base_stats={"value": integer(row["vendor_price_silver"])})
        if row["kind"] == "food":
            if key != "it_millwheel_loaf" or row["restores"] != "health over 10 s, out of combat":
                raise ValueError("Unmapped food effect")
            # BSItemSettings.FoodHealShare and BSCombatSettings.CombatSeconds.
            docs[path]["broken_sky_food"] = dict(duration_ms=10000, max_health_percent=100, combat_ms=6000)
        if row["kind"] == "accessory":
            if row["slot"] != "neck":
                raise ValueError("Unmapped accessory slot")
            docs[path]["armor_properties"] = {"slot": "neck"}
            docs[path]["requirements"] = {"level": integer(row["level"], 1)}
        items.append({"item_id": uid, "quantity": integer(entry["count"], 1)})
    docs[f"templates/quests/bs_{WELCOME}.json"] = {
        "template_type": "quest", "version": "1.0.0", "id": NETWORK_ID,
        "name": quest["title"], "description": quest["offer"],
        "level_required": integer(quest["level"], 1), "is_repeatable": False,
        "objectives": [{"id": 1, "objective_type": "talk_to_npc", "target_id": "bs_" + recipient,
                        "quantity_required": 1, "description": objective["tracker"]}],
        "rewards": {"experience": integer(reward["xp"]), "gold": integer(reward["silver"]),
                    "items": items}}
    docs["broken_sky.json"] = dict(quest="bs_" + WELCOME, giver="bs_" + giver,
                                   recipient="bs_" + recipient, positions=positions,
                                   audit=audit(catalog))
    return docs


def alder(catalog):
    """Export the authored market stall. Offer numbers are stable on the wire."""
    npc = catalog["npcs"]["npc_alder"]
    offers = ["it_millwheel_loaf", "it_glade_cider", "it_road_biscuit"]
    if npc.get("sells") != offers or npc.get("sells_after"):
        raise ValueError("Unmapped Alder catalog or prerequisite")
    x, z = catalog["npc_spots"]["npc_alder"]["cm"]
    ox, oz = catalog["npc_spots"]["npc_hegga"]["cm"]
    if not all(type(v) in (float, int) and math.isfinite(v) for v in (x, z, ox, oz)):
        raise ValueError("Invalid vendor position")
    docs = {
        "broken_sky_shop.json": dict(id="bs_npc_alder", x=(x-ox)/100, z=(z-oz)/100,
                                     offers=["bs_" + key for key in offers]),
        "templates/npcs/bs_npc_alder.json": dict(id="bs_npc_alder", name=npc["name"],
            description=npc["title"], category="citizen", npc_type="citizen"),
    }
    for key in offers:
        row = catalog["items"][key]
        price = integer(row["vendor_price_silver"], 1)
        if (row["kind"] != "food" or price > 65535
                or row["restores"] != "health over 10 s, out of combat"):
            raise ValueError("Unmapped Alder item")
        if key != "it_millwheel_loaf":  # The welcome quest already exports the loaf.
            docs[f"templates/item/bs_{key}.json"] = dict(id="bs_" + key, name=row["name"],
                description=row["description"], category="consumable", base_stats={"value": price},
                broken_sky_food=dict(duration_ms=10000, max_health_percent=100, combat_ms=6000))
    return docs


def check_loot(root, catalog, *, install_missing=False):
    """Check a staged West Field catalog before starting the game server."""
    from .creatures import monster_templates
    docs = monster_templates(catalog)
    required = {}
    for uid in docs["broken_sky_creatures.json"]["ids"]:
        rel = f"templates/monsters/{uid}.json"
        expected = docs[rel].get("loot_table")
        if not expected:
            continue
        actual = json.loads((root / rel).read_text(encoding="utf-8-sig"))
        if actual.get("id") != uid or actual.get("loot_table") != expected:
            raise ValueError(f"Unexpected monster loot table: {uid}")
        for drop in expected["common_drops"]:
            key = drop["item"]
            item = f"templates/item/{key}.json"
            if item not in docs or docs[item].get("id") != key:
                raise ValueError(f"Unknown loot item: {key}")
            required[item] = docs[item]
    missing = []
    for rel, item in required.items():
        path = root / rel
        if not path.exists():
            missing.append(rel)
        elif json.loads(path.read_text(encoding="utf-8-sig")) != item:
            raise ValueError(f"Conflicting loot template: {rel}")
    if missing and not install_missing:
        raise ValueError(f"Missing loot templates: {', '.join(missing)}")
    for rel in missing:
        path = root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("x", encoding="utf-8") as file:
            json.dump(required[rel], file, ensure_ascii=False, indent=2, allow_nan=False)
            file.write("\n")
    return sorted(required)


def export(catalog, output, *, kits=False, creatures=False, shop=False, respawn_overrides=None):
    documents = welcome(catalog)
    if shop:
        if not creatures:
            raise ValueError("Alder requires West Field food and combat rules")
        documents.update(alder(catalog))
    if creatures:
        from .creatures import monster_templates
        documents.update(monster_templates(catalog, respawn_overrides=respawn_overrides))
        # Odycer-only follow-up. The server admits each participant at death.
        documents[f"templates/quests/{FIRST_VICTORY}.json"] = {
            "template_type": "quest", "version": "1.0.0", "id": 710002,
            "name": "First victory in the West Field",
            "description": "Maera asks you to defeat a Driftstone. Anyone can help without joining a party.",
            "prerequisite_quest_id": "bs_" + WELCOME,
            "level_required": 1, "is_repeatable": False,
            "objectives": [{"id": 1, "objective_type": "kill_monster", "target_id": "bs_cr_driftstone",
                            "quantity_required": 1, "description": "Defeat a Driftstone in the West Field."}],
            "rewards": {"experience": 0, "gold": 5, "items": []},
        }
    if kits:
        from .kits import starting_kits
        gear = starting_kits(catalog)
        if documents.keys() & gear.keys():
            raise ValueError("Conflicting kit and quest templates")
        documents.update(gear)
    output.mkdir(parents=True, exist_ok=False)
    for name, body in documents.items():
        path = output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("x", encoding="utf-8") as file:
            json.dump(body, file, ensure_ascii=False, indent=2, allow_nan=False)
            file.write("\n")


    if creatures:
        check_loot(output, catalog)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, help="Fresh fixture directory outside the live server")
    parser.add_argument("--kits", action="store_true", help="Include the five starting loadouts")
    parser.add_argument("--creatures", action="store_true", help="Include monster templates and camp data")
    parser.add_argument("--shop", action="store_true", help="Include Alder's market stall with --creatures")
    loot = parser.add_mutually_exclusive_group()
    loot.add_argument("--install-loot", type=Path, help="Install only missing drops in a staged West Field runtime")
    loot.add_argument("--check-loot", type=Path, help="Verify drops in a staged West Field runtime")
    args = parser.parse_args()
    if args.shop and not args.creatures:
        parser.error("--shop requires --creatures")
    if (args.kits or args.creatures) and not args.output:
        parser.error("Template export requires --output")
    source = read_catalog()
    print(json.dumps(audit(source), indent=2))
    if args.install_loot:
        print(json.dumps(check_loot(args.install_loot, source, install_missing=True)))
    if args.check_loot:
        print(json.dumps(check_loot(args.check_loot, source)))
    if args.output:
        export(source, args.output, kits=args.kits, creatures=args.creatures, shop=args.shop)
