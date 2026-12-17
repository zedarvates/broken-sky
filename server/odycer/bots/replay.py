"""Display a private recording on L_Zone. No account login or live commands."""
import argparse
import json
import os
from pathlib import Path
import secrets
import subprocess
import time

from ..world import WEST_FIELD
from .sandbox import serve
from .duo import profile
from .unreal import command


class Playback:
    def __init__(self, source, role):
        self.role = role
        self.key = secrets.token_urlsafe(32)
        frames = [json.loads(row) for row in (source / "frames.jsonl").read_text().splitlines()]
        self.other = "Lyra" if role == "Aldric" else "Aldric"
        self.lyra = frames[0]["actors"]["Lyra"]["actor"]
        self.started = None
        self.shots = []
        events = [json.loads(row) for row in (source / "events.jsonl").read_text().splitlines()]
        # Show the final engagement while its target is still alive.
        covers = [e for e in events if e["action"] == "cover"]
        if not covers:
            raise ValueError("This recording contains no joint strike")
        impact = next(e["t"] for e in covers if e["target"] == covers[-1]["target"])
        def select(frame):
            actors = frame["actors"]
            own = dict(actors[role])
            peer = actors[self.other]
            if not any(row["actor"] == peer["actor"] for row in own["peers"]):
                raise ValueError("Expected recorded companion")
            return own
        def separation(frame):
            actors = frame["actors"]
            return abs(actors["Lyra"]["position"][0] - actors["Aldric"]["position"][0])
        self.shots = [select(max(frames[:12], key=separation)),
                      select(min(frames,key=lambda f:abs(f["t"]-impact))),
                      select(max(frames[-10:],key=separation))]

    def dispatch(self, path, body):
        if body.get("session") != self.key:
            raise ValueError
        if path == "/uo/logout":
            self.key = None
            return {}
        if path == "/uo/enter" and self.started is None and body.get("zone") == WEST_FIELD:
            return dict(self.shots[0], zone=WEST_FIELD, sequence=0, generation="1")
        if path != "/uo/input":
            raise ValueError
        if self.started is None:
            self.started = time.monotonic()
        elapsed = time.monotonic()-self.started
        idx = 0 if elapsed < 15 else 1 if elapsed < 23 else 2
        return dict(self.shots[idx], sequence=body["sequence"], blocked=False,
                    generation=str(body["sequence"]+1))


def render(source, role, engine, output, baseline=False, project_path=None):
    player = Playback(source, role)
    output.mkdir(parents=True, exist_ok=False)
    log = output / "engine.log"
    with serve(profile()) as arena:
        arena.dispatch = player.dispatch
        editor, project = command(engine, arena.port, log)[:2]
        if project_path is not None:
            project = str(Path(project_path).resolve(strict=True))
        args = [editor, project, "/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode",
                "-game", "-unattended", "-BSNoLoading", "-BSOdycerWestField", "-BSPartyReplay",
                "-RenderOffscreen", "-d3d12", "-windowed", "-ResX=1280", "-ResY=720", "-ForceRes",
                "-NoLiveCoding", "-nosound", "-nosplash", "-nop4", "-NoCrashDialog", "-NoAnalytics",
                "-NoAssetRegistryCache", "-NoScreenMessages", "-ExecCmds=t.MaxFPS 30",
                f"-ABSLOG={log}", f"-UserDir={output}", f"-BSAccountsPort={arena.port}"]
        if not baseline:
            args.append("-BSLocalLyra" if role == "Lyra" else f"-BSLyraActor={player.lyra}")
        env = dict(os.environ, BS_UO_TEST_SESSION=player.key, BS_UO_TEST_HERO="1")
        env.pop("TYPESAFE_API_KEY", None)
        subprocess.run(args, cwd=Path(project).parent, env=env, timeout=250, check=True,
                       creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
                       stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    text = log.read_text(errors="replace")
    if (("SkyParty Lyra HumanF" in text) == baseline or "SkyParty replay frame 3" not in text
            or "SkyClient stopped" in text or ": Error:" in text or len(list(output.rglob("Party-*.png"))) != 3):
        raise RuntimeError("Inspect engine.log")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("engine", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--role", choices=["Aldric","Lyra"], default="Aldric")
    parser.add_argument("--baseline", action="store_true", help="Keep both original bodies for comparison")
    parser.add_argument("--project", type=Path, help="Isolated development build of BrokenSky.uproject")
    args = parser.parse_args()
    render(args.source.resolve(), args.role, args.engine, args.output.resolve(), args.baseline, args.project)
