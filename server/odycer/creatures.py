"""Adapt authored creature data to the UO biome loader and Sky profile."""
import json
import math
import os
import re

from .catalog import DATA, integer


def parse_respawn_override_env(raw=None):
    """Parse BS_UO_RESPAWN_OVERRIDE (format '1:<creature_id>:<respawn_seconds>')."""
    if raw is None:
        raw = os.environ.get("BS_UO_RESPAWN_OVERRIDE", "")
    raw = raw.strip()
    if not raw:
        return {}
    parts = raw.split(":")
    if len(parts) != 3 or parts[0] != "1":
        raise ValueError("Invalid BS_UO_RESPAWN_OVERRIDE format")
    creature, seconds_text = parts[1], parts[2]
    if not re.fullmatch(r"cr_[a-z0-9_]{1,58}", creature) or not re.fullmatch(r"[1-9][0-9]*", seconds_text):
        raise ValueError("Invalid BS_UO_RESPAWN_OVERRIDE values")
    seconds = int(seconds_text)
    if not 5 <= seconds <= 3600:
        raise ValueError("BS_UO_RESPAWN_OVERRIDE seconds out of bounds (5..3600)")
    return {creature: seconds}


def number(value):
    if type(value) not in (int, float) or not math.isfinite(value):
        raise ValueError("Invalid creature measurement")
    return value


def bounds(pair):
    low, high = pair
    integer(low, 1)
    integer(high, low)
    return low


def level(value):
    if integer(value, 1) > 65535:
        raise ValueError("Invalid creature level")
    return value


def knight_hew(catalog, classes_path=DATA / "classes.json"):
    return _primary(catalog, classes_path, "cl_knight", "sk_hew", "slashing", 300)


def quick_shot(catalog, classes_path=DATA / "classes.json"):
    return _primary(catalog, classes_path, "cl_archer", "sk_quick_shot", "piercing", 3000)


def dawn_spark(catalog, classes_path=DATA / "classes.json"):
    return _primary(catalog, classes_path, "cl_mender", "sk_dawn_spark", "light", 2500)


def mending_light(catalog, classes_path=DATA / "classes.json"):
    skill, = [s for s in catalog["classes"]["cl_mender"]["skills"] if s["id"] == "sk_mending_light"]
    if (integer(skill["slot"]) != 2 or skill["target"] != "ally_or_self"
            or number(skill["cast_time_s"]) != 2 or number(skill["cooldown_s"]) != 0
            or set(skill["power"]) != {"heal"}):
        raise ValueError("Unsupported Mending Light profile")
    heal = skill["power"]["heal"]
    bounds(heal)
    reach = integer(skill["range_cm"], 1)
    cooldown = json.loads(classes_path.read_text(encoding="utf-8-sig"))["global_cooldown_s"]
    millis = round(1000 * number(cooldown))
    if not 1 <= millis <= 65535 or reach > 3000 or heal[1] > 65535:
        raise ValueError("Mending Light exceeds runtime limits")
    return dict(heal=heal, range_cm=reach, cooldown_ms=millis, cast_ms=2000,
                min_level=level(skill["learned_at_level"]))


def progression(classes_path=DATA / "classes.json"):
    levels = json.loads(classes_path.read_text(encoding="utf-8-sig"))["levels"]
    costs = levels["xp_to_next"]
    cap = integer(levels["max_level"], 1)
    if cap != 25 or not isinstance(costs, list) or len(costs) != cap - 1:
        raise ValueError("Invalid level ladder")
    if any(integer(cost, 1) > 0x7fffffff for cost in costs):
        raise ValueError("Level cost exceeds runtime limits")
    health = integer(levels["health_at_level_1"], 1)
    growth = integer(levels["health_per_level"], 1)
    power = number(levels["power_per_level"])
    kill = levels["kill_xp"]
    bonus = number(kill["above_per_level"])
    limit = integer(kill["above_most_levels"])
    falloff = number(kill["below_zero_at"])
    if (health != 100 or growth > 10000 or not 0 <= power <= 1 or not 0 <= bonus <= 1
            or limit > cap or not 0 < falloff <= 100):
        raise ValueError("Unsupported level scaling")
    return dict(max_level=cap, xp_to_next=costs, health_at_level_1=health, health_per_level=growth,
                power_per_level=power, above_per_level=bonus, above_most_levels=limit, below_zero_at=falloff)


def rune_bolt(catalog, classes_path=DATA / "classes.json"):
    profile = _primary(catalog, classes_path, "cl_mage", "sk_rune_bolt", "rune", 3000, cast=1.5)
    skill, = [s for s in catalog["classes"]["cl_mage"]["skills"] if s["id"] == "sk_rune_bolt"]
    speed = integer(skill["projectile_speed_cm_s"], 1)
    if speed != 3500:
        raise ValueError("Unsupported Rune Bolt speed")
    return dict(profile, cast_ms=round(skill["cast_time_s"] * 1000), speed_cm_s=speed)


def twin_cut(catalog, classes_path=DATA / "classes.json"):
    # BSCombatComponent spaces non-channel hits by 180 ms by default.
    profile = _primary(catalog, classes_path, "cl_skirmisher", "sk_twin_cut", "slashing", 220, hits=2)
    if profile["cooldown_ms"] <= 180:
        raise ValueError("Twin Cut overlaps the next action")
    return dict(profile, hits=2, gap_ms=180)


def _primary(catalog, classes_path, hero, key, kind, limit, hits=1, cast=0):
    skill, = [s for s in catalog["classes"][hero]["skills"] if s["id"] == key]
    fields = {"damage", "hits"} if hits > 1 else {"damage"}
    if (integer(skill["slot"], 1) != 1 or skill["target"] != "enemy" or number(skill["cast_time_s"]) != cast
            or skill["damage_kind"] != kind or set(skill["power"]) != fields
            or integer(skill["power"].get("hits", 1), 1) != hits):
        raise ValueError(f"Unsupported {key} profile")
    cooldown = json.loads(classes_path.read_text(encoding="utf-8-sig"))["global_cooldown_s"]
    millis = round(1000 * max(number(cooldown), number(skill["cooldown_s"])))
    damage = skill["power"]["damage"]
    bounds(damage)
    reach = integer(skill["range_cm"], 1)
    if not 1 <= millis <= 65535 or reach > limit or damage[1] > 65535:
        raise ValueError(f"{key} exceeds runtime limits")
    return dict(damage=damage, range_cm=reach, cooldown_ms=millis,
                min_level=level(skill["learned_at_level"]))


def driftstone_loot(catalog, drops, docs):
    entries = []
    kinds = {"it_driftstone_core": "loot", "it_drift_pebble": "accessory"}
    for drop in drops:
        key = drop["item"]
        if set(drop) != {"item", "chance"} or key not in kinds:
            raise ValueError("Unsupported Driftstone drop")
        row = catalog["items"][key]
        if row["id"] != key or row["kind"] != kinds.pop(key):
            raise ValueError("Invalid Driftstone item")
        uid = "bs_" + key
        item = dict(id=uid, name=row["name"], description=row["description"],
                    category="material", base_stats={"value": integer(row["vendor_price_silver"])})
        if row["kind"] == "accessory":
            if row["slot"] != "trinket":
                raise ValueError("Unsupported Driftstone accessory")
            item.update(category="armor", requirements={"level": level(row["level"])},
                        broken_sky=dict(slot=row["slot"], stats=row["stats"], role=row["role"]))
        docs[f"templates/item/{uid}.json"] = item
        entries.append(dict(item=uid, chance=drop["chance"], min_quantity=1, max_quantity=1))
    if kinds:
        raise ValueError("Incomplete Driftstone drops")
    return dict(category_fallback=False, currency=dict(enabled=False, chance=0), common_drops=entries)


def monster_templates(catalog, respawn_overrides=None):
    ox, oz = map(number, catalog["npc_spots"]["npc_hegga"]["cm"])
    docs, ids = {}, []
    if not 1 <= len(catalog["creatures"]) <= 256:
        raise ValueError("Invalid creature catalogue size")
    overrides = {}
    if respawn_overrides:
        if not isinstance(respawn_overrides, dict):
            raise ValueError("Invalid respawn overrides")
        for cid, sec in respawn_overrides.items():
            if cid not in catalog["creatures"]:
                raise ValueError(f"Unknown creature override: {cid}")
            if type(sec) is not int or not 5 <= sec <= 3600:
                raise ValueError(f"Invalid respawn override for {cid}")
            overrides[cid] = sec
    for key, row in sorted(catalog["creatures"].items()):
        if key != row["id"] or not re.fullmatch(r"cr_[a-z0-9_]{1,58}", key):
            raise ValueError("Invalid creature ID")
        uid = "bs_" + key
        ids.append(uid)
        health = integer(row["health"], 1)
        behaviour = row["behaviour"]
        if health > 2**24 or behaviour not in ("passive", "skittish", "territorial", "hostile"):
            raise ValueError("Invalid creature profile")
        hit = row["attack"]
        strength = 1
        if hit is not None:
            strength = bounds(hit["damage"])
            integer(hit["range_cm"], 1)
            if number(hit["interval_s"]) <= 0:
                raise ValueError("Invalid attack interval")
        elif behaviour in ("hostile", "territorial"):
            raise ValueError("Missing creature attack")
        xp = row.get("xp")
        if xp is not None:
            integer(xp)
        aggro = integer(row.get("aggro_radius_cm", 0))
        leash = integer(row.get("leash_cm", 0))
        if leash < aggro or (key == "cr_driftstone" and aggro == 0):
            raise ValueError("Invalid creature pursuit distances")
        speeds = row.get("speeds")
        if not isinstance(speeds, dict):
            raise ValueError("Missing creature speeds")
        walk = integer(speeds.get("walk_cm_s"), 1)
        run = integer(speeds.get("run_cm_s"), walk)
        if run > 1000 or (key == "cr_driftstone" and (run > 500 or leash > 6400)):
            raise ValueError("Unsupported creature movement")
        camps = []
        for spawn in row["spawns"]:
            x, z = map(number, spawn["cm"])
            x, z = (x-ox)/100, (z-oz)/100
            radius = number(spawn["radius_cm"])/100
            count = integer(spawn["count"], 1)
            if max(abs(x), abs(z), radius) > 100000 or radius <= 0 or count > 256:
                raise ValueError("Invalid camp")
            camps.append(dict(x=x, z=z, radius=radius, count=count, place=spawn["place"],
                              level=level(spawn.get("level", row["level"]))))
        for drop in row["drops"]:
            if drop["item"] != "silver" and drop["item"] not in catalog["items"]:
                raise ValueError("Unknown drop")
            if "quest" in drop and drop["quest"] not in catalog["quests"]:
                raise ValueError("Unknown drop condition")
            if not 0 <= number(drop["chance"]) <= 1:
                raise ValueError("Invalid drop probability")
            qty = drop.get("count", 1)
            if isinstance(qty, list):
                bounds(qty)
            else:
                integer(qty, 1)
        effective_respawn = overrides[key] if key in overrides else row["respawn_s"]
        docs[f"templates/monsters/{uid}.json"] = dict(
            id=uid, name=row["name"], template_type="monster",
            base_stats=dict(health=health, level=level(row["level"]), strength=strength),
            broken_sky=dict(behaviour=behaviour, xp=xp, attack=hit, camps=camps,
                            speeds=dict(walk_cm_s=walk, run_cm_s=run),
                            aggro_radius_cm=aggro, leash_cm=leash,
                            respawn_s=integer(effective_respawn, 1 if key == "cr_driftstone" else 0),
                            drops=row["drops"]))
        if key == "cr_driftstone":
            # BSCreature::Tick and BSCombatSettings::LeashHealShare.
            docs[f"templates/monsters/{uid}.json"]["broken_sky"].update(
                stand_percent=80, return_heal_percent_s=50)
            docs[f"templates/monsters/{uid}.json"]["loot_table"] = driftstone_loot(catalog, row["drops"], docs)
    docs["broken_sky_creatures.json"] = dict(version=2, ids=ids, sk_hew=knight_hew(catalog),
                                             sk_quick_shot=quick_shot(catalog),
                                             sk_dawn_spark=dawn_spark(catalog),
                                             sk_mending_light=mending_light(catalog),
                                             sk_twin_cut=twin_cut(catalog),
                                             sk_rune_bolt=rune_bolt(catalog),
                                             progression=progression())
    return docs
