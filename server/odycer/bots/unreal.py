"""Unattended Entry-map test with two existing development probes."""
import os
from pathlib import Path
import subprocess
import time

from .sandbox import serve


def command(engine, port, log):
    project = Path(__file__).resolve().parents[3] / "game/BrokenSky.uproject"
    editor = Path(engine).resolve() / "Engine/Binaries/Win64/UnrealEditor-Cmd.exe"
    return [str(editor), str(project), "/Engine/Maps/Entry?game=/Script/BrokenSky.BSOdycerMode",
            "-game", "-nullrhi", "-unattended", "-BSNoLoading", "-NoLiveCoding",
            "-nosound", "-nosplash", "-noanalytics", "-BSOdycerWelcome",
            "-BSOdycerProbe=1", "-NoAutoSave", f"-BSAccountsPort={port}",
            f"-abslog={log}"]


def verify(text, code):
    required = ("SkyClient isolated map=/Engine/Maps/Entry", "SkyClient admitted",
                "SkyClient confirmed local and remote movement", "SkyClient confirmed welcome reward")
    if (code or any(marker not in text for marker in required)
            or "SkyClient stopped" in text or "Fatal error:" in text or ": Error:" in text):
        raise RuntimeError("Unreal probe failed. Inspect the new log.")


def run(config, engine, output):
    folder = Path(output).resolve()
    if not Path(command(engine, 1, "")[0]).is_file():
        raise FileNotFoundError("Set the UE 5.9 installation directory")
    folder.mkdir(parents=True, exist_ok=False)
    children = []
    with serve(config) as arena:
        try:
            for world in arena.worlds:
                log = folder / f"client-{world.uid}.log"
                env = dict(os.environ, BS_UO_TEST_SESSION=arena.connect(world),
                           BS_UO_TEST_HERO=str(world.uid))
                env.pop("TYPESAFE_API_KEY", None)
                process = subprocess.Popen(command(engine, arena.port, log), env=env,
                                           stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                           stderr=subprocess.STDOUT,
                                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
                children.append((process, log))
            deadline = time.monotonic() + 330
            for process, log in children:
                code = process.wait(timeout=max(0, deadline - time.monotonic()))
                verify(log.read_text(encoding="utf-8-sig", errors="replace"), code)
            if [world.turn_ins for world in arena.worlds] != [1, 1]:
                raise RuntimeError("Expected one completion per character")
            return dict(mode="unreal-entry-fixture", status="passed",
                        inputs=[w.generation for w in arena.worlds],
                        logs=[str(log) for _, log in children])
        finally:
            for process, _ in children:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)
