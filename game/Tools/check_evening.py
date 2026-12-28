"""Verify local evening receipts and source fingerprints without running the game."""
import argparse
import hashlib
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
CLIENT = ("game/Source/BrokenSky/Net/BSOdycerMode.cpp", "game/Source/BrokenSky/Net/BSOdycerMode.h",
          "game/Source/BrokenSky/Net/BSOdycerRules.cpp", "game/Source/BrokenSky/Net/BSOdycerEvening.h",
          "game/Source/BrokenSky/Net/BSOdycerLogout.h")
GATEWAY = ("server/accounts/accounts/odycer_market.py", "server/odycer/gateway.py",
           "server/accounts/tests/test_evening.py")
SERVER = ("templates/broken_sky/evening.json", "src/game/party_checkpoint.zig", "src/game/party_system.zig",
          "src/sky_travel_save.zig", "src/networking/world_membership.zig",
          *("src/networking/handlers/" + name + ".zig" for name in (
              "broken_sky", "broken_sky_creatures", "broken_sky_evening", "broken_sky_session",
              "broken_sky_presence", "broken_sky_evening_test", "sky_caldeira")))


def require(condition, label):
    if not condition:
        raise RuntimeError(label)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("criterion", choices=("rules", "build", "transport", "seal"))
    parser.add_argument("proof", type=Path)
    parser.add_argument("zig", type=Path)
    args = parser.parse_args()
    proof = args.proof
    last = Path((proof / "last.txt").read_text().strip()).resolve()
    combat = Path((proof / "combat.txt").read_text().strip()).resolve()
    require(combat != last and all(run.parent == proof.resolve() for run in (last, combat)), "foreign receipt")
    files = [ROOT / f for f in CLIENT + GATEWAY] + [args.zig / f for f in SERVER]
    files += [proof / f for f in ("ue.log", "zig-build.log", "zig-test.log", "python.log", "last.txt")]
    files += [proof / f for f in ("combat.txt", "lab.py", "pair.py", "scenario.py", "scenario-combat.py", "combat.py")]
    files += [run / f for run in (last, combat) for f in ("receipt.json", "game.log", "game-restart.log")]
    clients = [last / "ue0", last / "ue1"]
    files += [client / "client.log" for client in clients]
    files += [client / "Saved/Screenshots/WindowsEditor/evening.png" for client in clients]
    files.append(clients[1] / "Saved/Screenshots/WindowsEditor/countdown.png")
    sums = {str(f): digest(f) for f in files}
    seal = proof / "sources.json"
    if args.criterion == "seal":
        seal.write_text(json.dumps(sums, indent=2), encoding="utf-8")
        return
    require(sums == json.loads(seal.read_text(encoding="utf-8")), "source or evidence changed")
    if args.criterion == "rules":
        raw = (proof / "zig-test.log").read_text(encoding="utf-8")
        require(re.search(r"All (\d+) tests passed\.", raw) and raw.count("...OK") >= 11, "timers")
    elif args.criterion == "transport":
        raw = (proof / "python.log").read_text(encoding="utf-8")
        require("test_scoped_f1" in raw and "test_http_pair" in raw and
                re.search(r"Ran [1-9]\d+ tests", raw) and raw.strip().endswith("OK"), "gateway")
        receipt = json.loads((last / "receipt.json").read_text())
        require(all(receipt.get(k) is True for k in ("two_bags", "two_silver", "temporary_leader",
            "leader_restored", "collective", "new_tls", "restored_party", "server_restart",
            "shutdown_barrier", "pg_stopped")), "paired server receipt")
        require(receipt["settings"] == 115 and receipt["admissions"] == 2, "F1")
        require(receipt.get("ue") and receipt.get("ue_exit") == [0, 0], "UE pair")
        for client in clients:
            log = (client / "client.log").read_text(errors="replace")
            require("Evening paired probe complete" in log and "SkyClient stopped" not in log
                    and "Error:" not in log, "client completion")
        hit = json.loads((combat / "receipt.json").read_text())
        require(hit["game_binary_sha256"] == receipt["game_binary_sha256"], "same server")
        require(hit["combat"] and hit["combat_bags"] and hit["seen"][-1][0] is False and
                0 < hit["returned_hp"] <= hit["seen"][-1][1] < hit["prior_hp"], "damage")
        for run, data in ((last, receipt), (combat, hit)):
            require(data["pg_stopped"] and data["phase"] == "done", "termination")
            require(all(data.get(key) == 0 for key in ("game_exit", "game_initial_exit",
                                                       "login_exit", "pg_stop_exit")), "service exit")
            require(data["connections"] == receipt["connections"], "same catalogue")
            for label in ("game", "game-restart"):
                require(data[label + "_log_sha256"] == digest(run / (label + ".log")), label)
    else:
        require("Result: Succeeded" in (proof / "ue.log").read_text(encoding="utf-8"), "UE")
        require("build-server success" in (proof / "zig-build.log").read_text(encoding="utf-8"), "Zig")
    print("MRV_PASS", args.criterion)


if __name__ == "__main__":
    main()
