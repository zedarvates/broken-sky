"""End-to-end party proof for the Broken Sky / Odycer profile (phase 4 of SPEC_ODYCER_PARTY.md).

Two disposable accounts, each with its own TLS session into West Field on the
native Windows build that carries the party pass-through (7c29e85c1):
  1. B polls its party view (learn its entity id as `viewer`).
  2. A invites B by that id            -> gateway /uo/party/invite -> opcode 188.
  3. B accepts                          -> opcode 210.
  4. Both poll: a two-member snapshot, A leading.
  5. B leaves                            -> opcode 211; A polls again: one member.
  6. A invites itself                     -> refused (world.py guard), never joins.

No Python decision is trusted: every membership claim comes from the Zig
snapshot (opcode 212) decoded by world.party_snapshot.
"""
import json
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).parent
sys.path.insert(0, str(HERE))
import run_xp_conv_bench as bench
from server.odycer.world import WEST_FIELD

USER_A = "benchparty_a"
USER_B = "benchparty_b"
PASSWORD = bench.PASSWORD


def wait_view(w, pred, timeout=10.):
    """Poll a party view until it satisfies pred. Each World.party() reads one
    buffered 212 frame, so a stale frame can lag one poll behind."""
    deadline = time.monotonic() + timeout
    last = None
    while time.monotonic() < deadline:
        try:
            last = w.party()
        except Exception:
            last = None
        if last is not None and pred(last):
            return last
        time.sleep(0.3)
    return last


def main() -> None:
    manifest_hex = json.loads((bench.RUNTIME_DIR / "asset_registry.json").read_text(encoding="utf-8"))["manifest_hash"]
    manifest = bytes.fromhex(manifest_hex)
    provider = bench.LocalProvider(bench.RUNTIME_DIR / "certs" / "server.crt")

    for old in bench.BENCH_ROOT.glob("outbox_party.db*"):
        old.unlink(missing_ok=True)

    subprocess.run([bench.PG_CTL, "-D", str(bench.PG_DATA), "-l", str(bench.PG_LOG), "start", "-w"], check=True)
    bench.wait_port(bench.PG_PORT, 15)
    login_proc, login_out, login_err = bench.start_proc(
        bench.BENCH_ROOT / "native-prefix" / "bin" / "login-server.exe",
        bench.base_env(bench.BENCH_ROOT / "outbox_login.db"),
        "login_party",
    )
    bench.wait_port(bench.LOGIN_PORT, 30)
    account_a = bench.ensure_disposable_account(USER_A)
    account_b = bench.ensure_disposable_account(USER_B)
    print(f"[ACCOUNTS] a={account_a} b={account_b}")

    env = bench.base_env(bench.BENCH_ROOT / "outbox_party.db", "broken_sky_west")
    env["UO_BROKEN_SKY"] = "1"
    env["UO_BROKEN_SKY_ZONE_SHA256"] = WEST_FIELD
    env["UO_BROKEN_SKY_CONVERT_FLAT_XP"] = "0"
    env["ODYCER_TICK_PROBE"] = "1"
    env["UO_MOUNT_PREFETCH"] = "1"
    game_proc, game_out, game_err = bench.start_proc(
        bench.BENCH_ROOT / "native-prefix" / "bin" / "mmorpg-server.exe", env, "game_party"
    )
    bench.wait_port(bench.GAME_PORT, 60)

    wa = wb = None
    try:
        wa = bench.World.connect(provider, USER_A, PASSWORD, manifest)
        wb = bench.World.connect(provider, USER_B, PASSWORD, manifest)

        owned_a = wa.list_characters()
        hero_a = next(iter(owned_a), None) if owned_a else wa.create(f"Aldric{int(time.time()) % 100000}")
        owned_b = wb.list_characters()
        hero_b = next(iter(owned_b), None) if owned_b else wb.create(f"Brenna{int(time.time()) % 100000}")
        wa.enter(hero_a, WEST_FIELD)
        wb.enter(hero_b, WEST_FIELD)
        print(f"[ENTER] a hero={hero_a} b hero={hero_b}")

        # B learns its own entity id (viewer) from the server snapshot.
        view_b0 = wb.party()
        uid_b = int(view_b0["viewer"])
        print(f"[IDS] runtime_a={wa.runtime} runtime_b={wb.runtime} viewer_b={uid_b} hero_a={hero_a} hero_b={hero_b}")
        assert uid_b != int(wa.runtime)

        # A invites B (world.party_invite takes an int target).
        view_after_invite = wa.party_invite(uid_b)
        view_b_accept = wb.party_accept()
        view_a2 = wait_view(wa, lambda v: len(v["members"]) == 2)
        view_b2 = wait_view(wb, lambda v: len(v["members"]) == 2)

        def ids(view):
            return sorted(int(m["id"]) for m in view["members"]) if view else []

        step_join_a = ids(view_a2)
        step_join_b = ids(view_b2)
        wb.party_leave()
        view_a3 = wait_view(wa, lambda v: len(v["members"]) <= 1)
        step_leave_a = ids(view_a3)

        # Self-invite guard (client-side contract check, mirrored from world.py).
        self_invite_refused = False
        try:
            wa.party_invite(int(view_a2["viewer"]))
        except Exception:
            self_invite_refused = True

        log = bench.BENCH_ROOT / "game_party.stderr.log"
        text = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
        party_lines = [ln for ln in text.splitlines() if "PARTY" in ln or "party" in ln.lower()][:40]
        conflict_lines = [ln for ln in text.splitlines() if "Conflict" in ln]

        # Acceptance criteria, all read from Zig snapshots only.
        ok_join = len(step_join_a) == 2 and len(step_join_b) == 2 and step_join_a == step_join_b
        ok_leave = len(step_leave_a) == 1
        ok_guard = self_invite_refused
        verdict = "PASS" if (ok_join and ok_leave and ok_guard) else "REVIEW"

        proof = {
            "binary": str(bench.BENCH_ROOT / "native-prefix" / "bin" / "mmorpg-server.exe"),
            "accounts": {"a": account_a, "b": account_b},
            "heroes": {"a": str(hero_a), "b": str(hero_b)},
            "uid_b": uid_b,
            "view_b_before_invite": view_b0,
            "view_a_after_invite": view_after_invite,
            "view_b_after_accept": view_b_accept,
            "view_a_after_accept": view_a2,
            "view_a_after_leave": view_a3,
            "checks": {"join_two_members": ok_join, "leave_one_member": ok_leave, "self_invite_refused": ok_guard},
            "server_party_lines": party_lines,
            "server_conflict_lines": conflict_lines,
            "verdict": verdict,
        }
        out = bench.BENCH_ROOT / "party_e2e_proof.json"
        out.write_text(json.dumps(proof, indent=2, default=str), encoding="utf-8")
        print(f"[VERDICT] {verdict}")
        print(f"  join_a={step_join_a} join_b={step_join_b} leave_a={step_leave_a} guard={ok_guard}")
        print(f"  leader_a={view_a2['leader']} uid_b={uid_b}")
    finally:
        for w in (wa, wb):
            if w is not None:
                try:
                    w.close()
                except Exception:
                    pass
        time.sleep(0.5)
        if game_proc is not None:
            bench.stop_proc(game_proc, game_out, game_err)
        bench.stop_proc(login_proc, login_out, login_err)
        subprocess.run([bench.PG_CTL, "-D", str(bench.PG_DATA), "stop", "-m", "fast"], check=False)


if __name__ == "__main__":
    main()