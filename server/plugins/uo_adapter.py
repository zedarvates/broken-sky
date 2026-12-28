"""Read-only Ultimate Odycer world authority adapter for plugin preview and override export.

Never mutates authored game data (creatures.json) or live databases.
"""
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import slots

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CREATURES_PATH = REPO_ROOT / "game" / "Content" / "BrokenSky" / "Data" / "creatures.json"

SUPPORTED_CAPABILITIES = {
    "housing.v1": {"apply_mode": "next-start"},
    "creatures.respawn.v1": {"apply_mode": "restart-required"},
    "dungeon.caldeira.v1": {"apply_mode": "next-start"},
    "trade.p2p.v1": {"apply_mode": "next-start"},
    "bots.llm-player.v1": {"apply_mode": "next-start"},
}


class UOAdapter:
    """Validates UO-authority addon manifests against authored Broken Sky / UO data."""

    def __init__(self, creatures_path=DEFAULT_CREATURES_PATH):
        self.creatures_path = Path(creatures_path)
        self._creatures = None

    def capabilities(self):
        return {k: dict(v) for k, v in SUPPORTED_CAPABILITIES.items()}

    def _load_creatures(self):
        if self._creatures is None:
            raw = json.loads(self.creatures_path.read_text(encoding="utf-8-sig"))
            rows = raw.get("creatures")
            if not isinstance(rows, list):
                raise ValueError("invalid creatures catalogue")
            table = {}
            for row in rows:
                cid = row.get("id")
                if isinstance(cid, str):
                    table[cid] = {
                        "name": row.get("name", cid),
                        "respawn_s": row.get("respawn_s"),
                    }
            self._creatures = table
        return self._creatures

    def inspect_package(self, package):
        meta = slots.effective_metadata(package)
        slot = package["slot"]
        if not slots.authority_allows(meta["authority"], "uo"):
            raise ValueError(
                f"{package['id']}: slot {slot} is not supported for authority uo"
            )
        for cap in meta["capabilities"]:
            if cap not in SUPPORTED_CAPABILITIES:
                raise ValueError(
                    f"{package['id']}: unavailable UO capability {cap}"
                )

        settings = package["settings"]
        if slot == "uo-creatures-respawn":
            creatures = self._load_creatures()
            cid = settings["creature"]
            if cid not in creatures:
                raise ValueError(f"{package['id']}: unknown UO creature {cid}")
            baseline = creatures[cid]["respawn_s"]
            if type(baseline) is not int or baseline < 1:
                raise ValueError(f"{package['id']}: creature {cid} has no valid respawn_s")
            return {
                "capability": "creatures.respawn.v1",
                "apply_mode": "restart-required",
                "creature": cid,
                "creature_name": creatures[cid]["name"],
                "baseline_respawn_s": baseline,
                "override_respawn_s": settings["respawn_seconds"],
                "changed": baseline != settings["respawn_seconds"],
            }

        if slot == "player-housing":
            slots.validate_optional_metadata(package, slots.get_slot(slot))
            slots.get_slot(slot)["validate"](settings)
            return {"capability": "housing.v1", "apply_mode": meta["apply_mode"], **settings}

        if slot == "dungeon-caldeira":
            return {
                "capability": "dungeon.caldeira.v1",
                "apply_mode": meta["apply_mode"],
                "enabled": settings["enabled"],
                "service_port": settings["service_port"],
                "difficulty": settings["difficulty"],
                "time_limit_minutes": settings["time_limit_minutes"],
                "staff_pairing": settings["staff_pairing"],
            }

        if slot == "uo-p2p-trade":
            return {
                "capability": "trade.p2p.v1",
                "apply_mode": meta["apply_mode"],
                "max_distance_m": settings["max_distance_m"],
                "timeout_seconds": settings["timeout_seconds"],
            }

        if slot == "llm-test-players":
            return {
                "capability": "bots.llm-player.v1",
                "apply_mode": meta["apply_mode"],
                "enabled": settings["enabled"],
                "provider": settings["provider"],
                "model": settings["model"],
                "api_key_env": settings["api_key_env"],
                "max_bots": settings["max_bots"],
            }

        raise ValueError(f"{package['id']}: no UO handler for slot {slot}")

    def export_overrides(self, active_packages):
        """Build an immutable per-instance override payload without editing authored files."""
        overrides = {"authority": "uo", "creatures_respawn": {}, "features": {}}
        for package in active_packages:
            impact = self.inspect_package(package)
            slot = package["slot"]
            if slot == "uo-creatures-respawn":
                overrides["creatures_respawn"][impact["creature"]] = {
                    "plugin_id": package["id"],
                    "version": package["version"],
                    "baseline_respawn_s": impact["baseline_respawn_s"],
                    "respawn_seconds": impact["override_respawn_s"],
                }
            else:
                overrides["features"][slot] = {
                    "plugin_id": package["id"],
                    "version": package["version"],
                    "settings": dict(package["settings"]),
                }
        return overrides
