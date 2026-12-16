"""Prepare a Linux Shipping realm on a build machine or inspect a staging host."""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys

from .bridge import Provider

ROOT = Path(__file__).resolve().parents[2]
MAP = "/Game/BrokenSky/Maps/L_Zone"
PG = Path("/usr/lib/postgresql/18/bin")


def build_command(root, engine, output):
    return [
        "bash", str(engine / "Engine/Build/BatchFiles/RunUAT.sh"), "BuildCookRun",
        f"-project={root / 'game/BrokenSky.uproject'}", "-target=BrokenSkyServer",
        "-server", "-noclient", "-serverplatform=Linux", "-serverconfig=Shipping",
        f"-map={MAP}", "-build", "-cook", "-stage", "-pak", "-iostore",
        "-archive", f"-archivedirectory={output}", "-nop4", "-unattended", "-utf8output",
    ]


def check_inputs(root, engine, output):
    errors = []
    base = engine / "Engine"
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        errors.append("Use a Linux x86-64 build host for this recipe.")
    if not shutil.which("bash"):
        errors.append("Bash is missing.")
    if (base / "Build/InstalledBuild.txt").exists():
        errors.append("Detected an installed engine. Use the source build for this server target.")
    for path in ("Build/BatchFiles/RunUAT.sh", "Binaries/Linux/UnrealEditor-Cmd"):
        if not (base / path).is_file():
            errors.append(f"Missing engine component {path}")
    try:
        info = json.loads((base / "Build/Build.version").read_text(encoding="utf-8-sig"))
        project = json.loads((root / "game/BrokenSky.uproject").read_text(encoding="utf-8-sig"))
        if f"{info['MajorVersion']}.{info['MinorVersion']}" != project["EngineAssociation"]:
            errors.append("Engine and project versions differ.")
    except (OSError, ValueError, KeyError, TypeError):
        errors.append("Cannot verify engine and project versions.")
    if output.exists() or output.is_symlink() or output.is_relative_to(root) or output.is_relative_to(engine):
        errors.append("Select a new output directory outside the checkout and engine.")
    if not (root / "game/Source/BrokenSkyServer.Target.cs").is_file():
        errors.append("Missing BrokenSkyServer target.")
    try:
        manifest = json.loads((root / "game/Tools/assets.json").read_text(encoding="utf-8"))
        zone = next(f for f in manifest["files"] if f["path"] == "game/Content/BrokenSky/Maps/L_Zone.umap")
        level = root / zone["path"]
        if level.stat().st_size != zone["size"]:
            errors.append("L_Zone.umap size differs from assets.json.")
        else:
            with level.open("rb") as source:
                digest = hashlib.sha256()
                for block in iter(lambda: source.read(1024 * 1024), b""):
                    digest.update(block)
                if digest.hexdigest() != zone["sha256"]:
                    errors.append("L_Zone.umap checksum differs from assets.json.")
    except (OSError, ValueError, KeyError, TypeError, StopIteration):
        errors.append("Cannot verify L_Zone.umap. Check game/Tools/assets.json and fetch the matching map.")
    try:
        def git(*args):
            return subprocess.check_output(
                ["git", *args], cwd=root, stderr=subprocess.PIPE,
                env=dict(os.environ, GIT_NO_LAZY_FETCH="1"), timeout=60,
            ).decode()

        tracked = git("ls-files", "-t", "-z", "--", "game").split("\0")
        if any(entry.startswith("S ") for entry in tracked):
            errors.append("Sparse checkout omits game files. Materialize the game tree before packaging.")
        paths = git("lfs", "ls-files", "--name-only").splitlines()
        assets = [root / p for p in paths if p.startswith("game/")]
        if not assets:
            errors.append("No game LFS entries found. Verify the complete checkout.")
        missing = 0
        for path in assets:
            try:
                with path.open("rb") as source:
                    prefix = source.read(48)
                    missing += int(not prefix or prefix.startswith(b"version https://git-lfs."))
            except OSError:
                missing += 1
        if missing:
            errors.append(f"{missing} game LFS paths are absent, empty or still pointers.")
    except (OSError, subprocess.SubprocessError, UnicodeError):
        errors.append("Cannot list game assets. Check Git LFS and the local Git objects.")
    return errors


def inspect_host(root, launcher):
    errors = []
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        errors.append("This deployment recipe targets Linux x86-64.")
    if hasattr(os, "geteuid") and os.geteuid() == 0:
        errors.append("Run as the unprivileged service account.")
    if not shutil.which("git"):
        errors.append("Git is missing.")
    for name in ("venv", "ensurepip"):
        if importlib.util.find_spec(name) is None:
            errors.append(f"Missing Python module {name}.")
    tools = ("postgres", "pg_ctl", "psql", "initdb", "pg_dump", "pg_restore")
    missing = [tool for tool in tools if not (PG / tool).is_file() or not os.access(PG / tool, os.X_OK)]
    if missing:
        errors.append("Missing PostgreSQL 18 tools: " + ", ".join(missing))
    for path in ("server/accounts/run.py", "server/accounts/requirements.txt",
                 "game/Content/BrokenSky/Data/classes.json", "game/Content/BrokenSky/Data/races.json"):
        if not (root / path).is_file():
            errors.append(f"Missing {path}")
    try:
        provider = Provider()
        if not provider.host.strip():
            errors.append("Empty BS_ODYCER_HOST.")
    except (OSError, ValueError, KeyError):
        errors.append("Check BS_ODYCER_HOST, BS_ODYCER_PORT, BS_ODYCER_ISSUER, BS_ODYCER_GAME_PORT and BS_ODYCER_CA.")
    if not launcher.is_file() or not os.access(launcher, os.X_OK):
        errors.append("Missing or non-executable Linux realm launcher.")
    return errors


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    build = commands.add_parser("package", help="Check inputs and show the command by default")
    build.add_argument("--engine", type=Path, required=True)
    build.add_argument("--output", type=Path, required=True)
    build.add_argument("--execute", action="store_true", help="Run UAT only after successful checks")
    host = commands.add_parser("host", help="Inspect local dependencies without starting services")
    host.add_argument("--launcher", type=Path, required=True)
    args = parser.parse_args(argv)
    if args.action == "package":
        engine = args.engine.resolve()
        output = args.output.parent.resolve() / args.output.name
        errors = check_inputs(ROOT, engine, output)
        command = build_command(ROOT, engine, output)
    else:
        errors = inspect_host(ROOT, args.launcher)
        command = None
    report = {"mode": args.action, "errors": errors, "deployment_verified": False}
    if command:
        report["argv"] = command
    print(json.dumps(report, indent=2), flush=True)
    if errors:
        return 1
    if command and args.execute:
        output.mkdir(parents=True, exist_ok=False)
        return subprocess.run(command, cwd=engine).returncode
    return 0


if __name__ == "__main__":
    sys.exit(main())
