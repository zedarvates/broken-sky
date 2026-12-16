"""Export the default new-character loadouts from Broken Sky's authored gear."""
from pathlib import Path
import re


CLASSES = ("cl_knight", "cl_archer", "cl_mage", "cl_mender", "cl_skirmisher")
CONFIG = Path(__file__).resolve().parents[2] / "game/Config/DefaultGame.ini"
ARMOR = {"chest", "hands", "legs", "feet"}


def class_gear(config):
    hands = {}
    for line in config.read_text(encoding="utf-8-sig").splitlines():
        if not line.startswith("+ClassGear="):
            continue
        hero = re.match(r'^\+ClassGear=\(Id="(cl_[a-z_]+)",', line)
        parts = re.findall(r'(MainHand|OffHand)=\(ItemId="(it_[a-z0-9_]+)"', line)
        if not hero or hero[1] in hands or not parts or len(dict(parts)) != len(parts):
            raise ValueError("Invalid ClassGear record")
        gear = dict(parts)
        if "MainHand" not in gear or len(parts) != line.count("ItemId="):
            raise ValueError("Incomplete ClassGear record")
        slots = {"main_hand": gear["MainHand"]}
        # StartingPieces treats a pair using the same item ID as one item.
        if gear.get("OffHand", gear["MainHand"]) != gear["MainHand"]:
            slots["off_hand"] = gear["OffHand"]
        hands[hero[1]] = slots
    if set(hands) != set(CLASSES):
        raise ValueError("Unexpected class gear table")
    return hands


def starting_kits(catalog, config=CONFIG):
    from .catalog import integer

    slots = class_gear(config)
    if set(catalog["classes"]) != set(slots):
        raise ValueError("Class catalog mismatch")
    for key, row in catalog["items"].items():
        if "start_for" not in row:
            continue
        hero = row["start_for"]
        slot = row.get("slot")
        if hero not in slots or slot not in ARMOR or slot in slots[hero]:
            raise ValueError("Unknown or duplicate starting armor slot")
        slots[hero][slot] = key
    documents = {}
    for hero, pieces in slots.items():
        expected = ARMOR | {"main_hand"}
        if hero == "cl_knight":
            expected.add("off_hand")
        if set(pieces) != expected:
            raise ValueError("Incomplete starting kit")
        for slot, key in pieces.items():
            row = catalog["items"][key]
            weapon = slot == "main_hand"
            if (row["kind"] != ("weapon" if weapon else "armour") or row["id"] != key
                    or row.get("for_class", hero) != hero or integer(row["level"], 1) != 1
                    or (not weapon and row["slot"].replace(" ", "_") != slot)):
                raise ValueError("Incompatible starting item")
            uid = "bs_" + key
            doc = dict(id=uid, name=row["name"], description=row["description"],
                       category="weapon" if weapon else "armor", requirements={"level": 1},
                       base_stats={"value": integer(row["vendor_price_silver"])})
            if not weapon:
                doc["armor_properties"] = dict(slot=slot, armor_value=integer(row["stats"].get("armour", 0)))
            path = f"templates/item/{uid}.json"
            if path in documents:
                raise ValueError("Repeated starting item")
            documents[path] = doc
            pieces[slot] = uid
    documents["broken_sky_kits.json"] = slots
    return documents
