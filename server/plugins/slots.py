"""Typed extension-point (slot) registry for Broken Sky and Ultimate Odycer addons."""
import json
import re

TARGETS = ("client", "server", "combined")
AUTHORITIES = ("unreal", "uo", "any")
APPLY_MODES = ("next-start", "hot-apply", "controlled-reload", "restart-required")
DIFFICULTIES = ("easy", "normal", "hard", "nightmare")
LLM_PROVIDERS = ("jev-typesafe", "openai-compatible", "local-offline")


def _require(condition, message):
    if not condition:
        raise ValueError(message)


def _int_range(settings, key, low, high):
    value = settings[key]
    _require(type(value) is int and low <= value <= high,
             f"{key} must be an integer in {low}..{high}")
    return value


def _bool(settings, key):
    value = settings[key]
    _require(type(value) is bool, f"{key} must be a boolean")
    return value


def _validate_quest_tracker(settings):
    _require(isinstance(settings, dict) and set(settings) == {"max_quests", "gap"},
             "expected max_quests and gap only")
    _int_range(settings, "max_quests", 1, 5)
    _int_range(settings, "gap", 0, 12)


def _format_quest_tracker(settings):
    return f"1:{settings['max_quests']}:{settings['gap']}"


def _validate_dungeon_caldeira(settings):
    expected = {"enabled", "service_port", "difficulty", "time_limit_minutes", "staff_pairing"}
    _require(isinstance(settings, dict) and set(settings) == expected,
             "expected enabled, service_port, difficulty, time_limit_minutes and staff_pairing only")
    _bool(settings, "enabled")
    _int_range(settings, "service_port", 1024, 65535)
    _require(settings["difficulty"] in DIFFICULTIES,
             f"difficulty must be one of {', '.join(DIFFICULTIES)}")
    _int_range(settings, "time_limit_minutes", 1, 120)
    _bool(settings, "staff_pairing")


def _format_dungeon_caldeira(settings):
    enabled = 1 if settings["enabled"] else 0
    pairing = 1 if settings["staff_pairing"] else 0
    return (f"1:{enabled}:{settings['service_port']}:{settings['difficulty']}:"
            f"{settings['time_limit_minutes']}:{pairing}")


def _validate_uo_creatures_respawn(settings):
    _require(isinstance(settings, dict) and set(settings) == {"creature", "respawn_seconds"},
             "expected creature and respawn_seconds only")
    creature = settings["creature"]
    _require(isinstance(creature, str) and re.fullmatch(r"cr_[a-z0-9_]{1,61}", creature),
             "creature must match cr_<id>")
    _int_range(settings, "respawn_seconds", 5, 3600)


def _format_uo_creatures_respawn(settings):
    return f"1:{settings['creature']}:{settings['respawn_seconds']}"


def _validate_uo_p2p_trade(settings):
    _require(isinstance(settings, dict) and set(settings) == {"max_distance_m", "timeout_seconds"},
             "expected max_distance_m and timeout_seconds only")
    _int_range(settings, "max_distance_m", 2, 20)
    _int_range(settings, "timeout_seconds", 10, 300)


def _format_uo_p2p_trade(settings):
    return f"1:{settings['max_distance_m']}:{settings['timeout_seconds']}"


def _validate_llm_test_players(settings):
    expected = {
        "enabled", "provider", "model", "api_key_env",
        "endpoint_host", "endpoint_path",
        "timeout_seconds", "confidence_threshold_pct", "max_bots",
    }
    _require(isinstance(settings, dict) and set(settings) == expected,
             "expected enabled, provider, model, api_key_env, endpoint_host, endpoint_path, "
             "timeout_seconds, confidence_threshold_pct and max_bots only")
    _bool(settings, "enabled")
    _require(settings["provider"] in LLM_PROVIDERS,
             f"provider must be one of {', '.join(LLM_PROVIDERS)}")
    model = settings["model"]
    _require(isinstance(model, str) and re.fullmatch(r"[a-zA-Z0-9._:/-]{1,64}", model),
             "invalid model identifier")
    key_env = settings["api_key_env"]
    _require(isinstance(key_env, str) and (
        key_env == "" or re.fullmatch(r"[A-Z][A-Z0-9_]{1,63}", key_env)
    ), "api_key_env must be an environment variable name (never a secret value)")
    host = settings["endpoint_host"]
    _require(isinstance(host, str) and (
        host == "" or re.fullmatch(r"[a-zA-Z0-9.-]{1,120}(?::[0-9]{1,5})?", host)
    ), "endpoint_host must be a hostname[:port] without scheme or credentials")
    path = settings["endpoint_path"]
    _require(isinstance(path, str) and (
        path == "" or re.fullmatch(r"/[a-zA-Z0-9._/-]{0,127}", path)
    ), "endpoint_path must start with /")
    _int_range(settings, "timeout_seconds", 1, 30)
    _int_range(settings, "confidence_threshold_pct", 50, 99)
    _int_range(settings, "max_bots", 1, 8)


def _format_llm_test_players(settings):
    enabled = 1 if settings["enabled"] else 0
    return "|".join([
        "1",
        str(enabled),
        settings["provider"],
        settings["model"],
        settings["api_key_env"],
        settings["endpoint_host"],
        settings["endpoint_path"],
        str(settings["timeout_seconds"]),
        str(settings["confidence_threshold_pct"]),
        str(settings["max_bots"]),
    ])


def _validate_profession(settings):
    _require(isinstance(settings, dict) and set(settings) == {"first_recipe", "show_stock"},
             "expected first_recipe and show_stock")
    _int_range(settings, "first_recipe", 1, 4)
    _int_range(settings, "show_stock", 0, 1)


def _format_profession(settings):
    return f"1:{settings['first_recipe']}:{settings['show_stock']}"


_HOUSING_LIMITS = {
    "houses_per_character": (1, 1),
    "max_visitors": (0, 8),
    "max_furniture": (1, 100),
    "invitation_seconds": (10, 600),
    "extension_seconds": (0, 604800),
}
_HOUSING_FLAGS = {"enabled", "allow_direct_visit", "allow_offline_visits", "allow_extensions",
                  "allow_helper_contributions", "offline_construction", "garden_enabled"}


def _validate_housing(settings):
    _require(isinstance(settings, dict) and set(settings) == _HOUSING_FLAGS | _HOUSING_LIMITS.keys(),
             "expected exactly the Housing V1 settings")
    for key in _HOUSING_FLAGS:
        _bool(settings, key)
    for key, bounds in _HOUSING_LIMITS.items():
        _int_range(settings, key, *bounds)


SLOTS = {
    "player-housing": {
        "target": "combined",
        "authority": "uo",
        "apply_mode": "next-start",
        "capabilities": ["housing.v1"],
        "env_var": "BS_HOUSING_ADDON",
        "validate": _validate_housing,
        "format_env": lambda settings: json.dumps(settings, separators=(",", ":"), sort_keys=True),
    },
    **{"profession-" + name: dict(target="client", authority="unreal", apply_mode="next-start",
                                   capabilities=[], env_var="BS_" + name.upper(),
                                   validate=_validate_profession, format_env=_format_profession)
       for name in ("mining", "smithing", "herbalism", "alchemy",
                    "woodcutting", "carpentry", "fishing", "cooking")},
    "quest-tracker": {
        "target": "client",
        "authority": "unreal",
        "apply_mode": "next-start",
        "capabilities": [],
        "env_var": "BS_TRACKER_LAYOUT",
        "validate": _validate_quest_tracker,
        "format_env": _format_quest_tracker,
    },
    "dungeon-caldeira": {
        "target": "combined",
        "authority": "any",
        "apply_mode": "next-start",
        "capabilities": ["dungeon.caldeira.v1"],
        "env_var": "BS_CALDEIRA_ADDON",
        "validate": _validate_dungeon_caldeira,
        "format_env": _format_dungeon_caldeira,
    },
    "uo-creatures-respawn": {
        "target": "server",
        "authority": "uo",
        "apply_mode": "restart-required",
        "capabilities": ["creatures.respawn.v1"],
        "env_var": "BS_UO_RESPAWN_OVERRIDE",
        "validate": _validate_uo_creatures_respawn,
        "format_env": _format_uo_creatures_respawn,
    },
    "uo-p2p-trade": {
        "target": "combined",
        "authority": "any",
        "apply_mode": "next-start",
        "capabilities": ["trade.p2p.v1"],
        "env_var": "BS_P2P_TRADE_ADDON",
        "validate": _validate_uo_p2p_trade,
        "format_env": _format_uo_p2p_trade,
    },
    "llm-test-players": {
        "target": "server",
        "authority": "any",
        "apply_mode": "next-start",
        "capabilities": ["bots.llm-player.v1"],
        "env_var": "BS_LLM_BOTS_ADDON",
        "validate": _validate_llm_test_players,
        "format_env": _format_llm_test_players,
    },
}


def get_slot(name):
    _require(isinstance(name, str) and name in SLOTS, "unsupported extension point")
    return SLOTS[name]


def effective_metadata(package):
    spec = get_slot(package["slot"])
    return {
        "target": package.get("target", spec["target"]),
        "authority": package.get("authority", spec["authority"]),
        "apply_mode": package.get("apply_mode", spec["apply_mode"]),
        "capabilities": list(package.get("capabilities", spec["capabilities"])),
    }


def authority_allows(package_authority, target_authority):
    if package_authority == "any":
        return True
    return package_authority == target_authority


def validate_optional_metadata(data, spec):
    if data["slot"] == "player-housing" or data["id"] == "housing":
        _require(data["slot"] == "player-housing" and data["id"] == "housing"
                 and data["version"] == "1.0.0" and data["api"] == ">=1.0.0 <2.0.0"
                 and data["author"] == "Broken Sky / Ultimate Odycer"
                 and all(data.get(k) == spec[k] for k in ("target", "authority", "apply_mode", "capabilities")),
                 "invalid Housing V1 identity or metadata")
    if "target" in data:
        _require(data["target"] == spec["target"],
                 f"target must be {spec['target']} for slot {data['slot']}")
    if "authority" in data:
        _require(data["authority"] in AUTHORITIES, "invalid authority")
        if spec["authority"] != "any":
            _require(data["authority"] == spec["authority"],
                     f"authority must be {spec['authority']} for slot {data['slot']}")
    if "apply_mode" in data:
        _require(data["apply_mode"] in APPLY_MODES, "invalid apply_mode")
    if "capabilities" in data:
        caps = data["capabilities"]
        _require(isinstance(caps, list) and len(caps) <= 16
                 and all(isinstance(c, str) and re.fullmatch(r"[a-z][a-z0-9._-]{0,63}", c) for c in caps),
                 "invalid capabilities list")
