"""Tests for multi-slot addons, Caldeira registration and the read-only UO adapter."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import manage
import preview
import uo_adapter


class MultiSlotAddons(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.db = self.root / "instance.sqlite"

    def cli(self, *args, error=None):
        result = subprocess.run(
            [sys.executable, "-I", "-B", HERE / "manage.py", "--db", self.db, *args],
            capture_output=True, text=True, timeout=10,
        )
        if error:
            self.assertEqual(result.returncode, 1, result)
            self.assertIn(error, result.stderr)
            return None
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_slots_command_lists_all_registered_slots(self):
        info = self.cli("slots")
        self.assertEqual(
            set(info),
            {
                "quest-tracker", "dungeon-caldeira", "player-housing",
                "profession-mining", "profession-smithing", "profession-herbalism", "profession-alchemy",
                "profession-woodcutting", "profession-carpentry", "profession-fishing", "profession-cooking",
                "uo-creatures-respawn", "uo-p2p-trade", "llm-test-players",
            },
        )
        self.assertEqual(info["dungeon-caldeira"]["env_var"], "BS_CALDEIRA_ADDON")
        self.assertEqual(info["uo-creatures-respawn"]["authority"], "uo")
        self.assertEqual(info["llm-test-players"]["env_var"], "BS_LLM_BOTS_ADDON")

    def test_practice_addons_can_be_switched_independently(self):
        jobs = ("woodcutting", "carpentry", "fishing", "cooking")
        for job in jobs:
            self.cli("install", HERE / (job + ".json"))
            self.cli("enable", "profession-" + job)
        expected = {"BS_" + job.upper(): "1:1:1" for job in jobs}
        expected["BS_TRACKER_LAYOUT"] = ""
        self.assertEqual(self.cli("environment"), expected)
        self.cli("disable", "profession-carpentry")
        expected["BS_CARPENTRY"] = "0"
        self.assertEqual(self.cli("environment"), expected)

    def test_coexisting_slots_and_environment_cleanup(self):
        for name in ("compact.json", "caldeira.json", "west_field_respawn.json", "p2p_trade.json", "jev_bots.json"):
            self.cli("install", HERE / name)
        for pid in ("compact-tracker", "caldeira-dungeon", "west-field-respawn", "p2p-trade", "jev-test-players"):
            self.cli("enable", pid)

        env = self.cli("environment")
        self.assertEqual(env, {
            "BS_TRACKER_LAYOUT": "1:3:2",
            "BS_CALDEIRA_ADDON": "1:1:8765:normal:45:1",
            "BS_UO_RESPAWN_OVERRIDE": "1:cr_driftstone:60",
            "BS_P2P_TRADE_ADDON": "1:6:60",
            "BS_LLM_BOTS_ADDON": "1|1|jev-typesafe|jev-latest|TYPESAFE_API_KEY|api.typesafe.ai|/v1/systemone|5|85|2",
        })

        self.cli("disable", "caldeira-dungeon")
        self.cli("disable", "jev-test-players")
        env_after = self.cli("environment")
        self.assertEqual(env_after["BS_CALDEIRA_ADDON"], "")
        self.assertEqual(env_after["BS_LLM_BOTS_ADDON"], "")
        self.assertEqual(env_after["BS_UO_RESPAWN_OVERRIDE"], "1:cr_driftstone:60")

        full = self.cli("environment", "--full")
        self.assertEqual(set(full), set(env) | {
            "BS_MINING", "BS_SMITHING", "BS_HERBALISM", "BS_ALCHEMY",
            "BS_WOODCUTTING", "BS_CARPENTRY", "BS_FISHING", "BS_COOKING", "BS_HOUSING_ADDON",
        })

    def test_llm_bots_addon_rejects_raw_secrets_and_allows_custom_provider(self):
        base = json.loads((HERE / "jev_bots.json").read_text(encoding="utf-8"))
        for bad_settings, msg in [
            ({"api_key_env": "sk-live-secret-123"}, "api_key_env"),
            ({"endpoint_host": "https://user:pass@api.example.com"}, "endpoint_host"),
            ({"provider": "unknown-llm"}, "provider"),
        ]:
            pkg = dict(base, id="custom-bots", settings=dict(base["settings"], **bad_settings))
            path = self.root / "bad_bots.json"
            path.write_text(json.dumps(pkg), encoding="utf-8")
            self.cli("install", path, error=msg)

        custom = dict(
            base,
            id="local-ollama-bots",
            settings=dict(
                base["settings"],
                provider="openai-compatible",
                model="qwen2.5:7b",
                api_key_env="MY_LOCAL_LLM_KEY",
                endpoint_host="127.0.0.1:11434",
                endpoint_path="/v1/chat/completions",
                confidence_threshold_pct=75,
                max_bots=4,
            ),
        )
        custom_path = self.root / "custom_bots.json"
        custom_path.write_text(json.dumps(custom), encoding="utf-8")
        self.cli("install", custom_path)
        self.cli("enable", "local-ollama-bots")
        self.assertEqual(
            self.cli("environment")["BS_LLM_BOTS_ADDON"],
            "1|1|openai-compatible|qwen2.5:7b|MY_LOCAL_LLM_KEY|127.0.0.1:11434|/v1/chat/completions|5|75|4",
        )


class UOAuthorityAdapterTests(unittest.TestCase):
    def test_uo_profile_preview_cli_against_real_creatures_data(self):
        cmd = [
            sys.executable, "-I", "-B", HERE / "preview.py",
            HERE / "catalog.json", HERE / "profile_uo.json",
            "--authority", "uo", "--uo-adapter",
        ]
        result = subprocess.run(cmd, capture_output=True, text=True, check=True)
        plan = json.loads(result.stdout)
        self.assertEqual(plan["authority"], "uo")
        self.assertEqual(plan["effect"], "restart required")
        self.assertEqual(plan["impact"]["west-field-respawn"]["creature"], "cr_driftstone")
        self.assertEqual(plan["impact"]["west-field-respawn"]["baseline_respawn_s"], 45)
        self.assertEqual(plan["impact"]["west-field-respawn"]["override_respawn_s"], 60)
        self.assertTrue(plan["impact"]["west-field-respawn"]["changed"])
        self.assertEqual(plan["impact"]["caldeira-dungeon"]["service_port"], 8765)
        self.assertEqual(plan["impact"]["p2p-trade"]["max_distance_m"], 6)

    def test_authority_isolation_rejects_mismatched_slots(self):
        adapter = uo_adapter.UOAdapter()
        with self.assertRaisesRegex(ValueError, "authority uo"):
            preview.preview(
                HERE / "catalog.json", {"compact-tracker": "1.0.0"},
                authority="uo", adapter=adapter,
            )
        with self.assertRaisesRegex(ValueError, "authority unreal"):
            preview.preview(
                HERE / "catalog.json", {"west-field-respawn": "1.0.0"},
                authority="unreal",
            )

    def test_unknown_creature_is_rejected_and_overrides_export_is_immutable(self):
        adapter = uo_adapter.UOAdapter()
        bad = json.loads((HERE / "west_field_respawn.json").read_text(encoding="utf-8"))
        bad["settings"]["creature"] = "cr_does_not_exist"
        with self.assertRaisesRegex(ValueError, "unknown UO creature"):
            adapter.inspect_package(bad)

        good = [
            manage.read_package(HERE / "west_field_respawn.json"),
            manage.read_package(HERE / "caldeira.json"),
            manage.read_package(HERE / "p2p_trade.json"),
        ]
        exported = adapter.export_overrides(good)
        self.assertEqual(exported["creatures_respawn"]["cr_driftstone"]["baseline_respawn_s"], 45)
        self.assertEqual(exported["creatures_respawn"]["cr_driftstone"]["respawn_seconds"], 60)
        self.assertIn("dungeon-caldeira", exported["features"])
        self.assertIn("uo-p2p-trade", exported["features"])


if __name__ == "__main__":
    unittest.main()
