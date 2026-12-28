"""Audit isolated smoke, menu layout and input runs without launching the game.

Pass a folder containing smoke720, fit720, edges720 and the same names with
1080. Capture each with docs/visual-review/pipeline.py. Inspect PNGs separately.
"""
import argparse
from pathlib import Path
import re
import sys

TESTS = Path(__file__).resolve().parent
sys.path.insert(0, str(TESTS.parents[2] / "docs/visual-review"))
from pipeline import digest, verify

SCRIPTS = {"smoke": "smoke", "fit": "hud_menu_fit", "edges": "qa_hud_edges"}
RECT = re.compile(r"BSUIState: part (\w+)\s+\S+.*?widget (-?\d+),(-?\d+) to (-?\d+),(-?\d+)")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def clearance(a, b):
    """Signed separation along the better separated axis, in screen pixels."""
    return max(a[0] - b[2], b[0] - a[2], a[1] - b[3], b[1] - a[3])


def check_layout(log, size, expected_count):
    frames = log.split("BSUIState: picture ")[1:]
    require(len(frames) == expected_count, f"Expected {expected_count} geometry snapshots")
    gaps = []
    scales = ["1.00", "0.80"] + ["1.30"] * 4 if expected_count == 6 else ["1.00"]
    for i, frame in enumerate(frames):
        require(frame.startswith(f"{size[0]} x {size[1]},"), "Wrong viewport")
        require(f"player's {scales[i]})" in frame.splitlines()[0], "Wrong UI setting")
        parts = {name: tuple(map(int, coords)) for name, *coords in RECT.findall(frame)}
        for key in ("menu", "mountbar", "actionbar"):
            require(key in parts, f"Missing {key} at snapshot {i+1}")
            x1, y1, x2, y2 = parts[key]
            require(0 <= x1 < x2 <= size[0] and 0 <= y1 < y2 <= size[1],
                    f"Invalid {key} bounds at snapshot {i+1}")
        menu = parts["menu"]
        if expected_count == 6:
            require(("bag" in parts) == (i in (3, 4)), f"Unexpected bag state {i+1}")
        for key in ("mountbar", "actionbar", "bag"):
            if key in parts:
                gap = clearance(menu, parts[key])
                require(gap > 0, f"Menu touches {key} at snapshot {i+1}: {menu}, {parts[key]}")
                if key == "mountbar":
                    gaps.append(gap)
    return gaps


def audit(root):
    binaries = set()
    for height in (720, 1080):
        size = [height * 16 // 9, height]
        for tag, name in SCRIPTS.items():
            path = root / f"{tag}{height}"
            data = verify(path)
            settings = data["settings"]
            require(settings["mode"] == "Unreal" and settings["size"] == size and
                    settings["map"] == "/Game/BrokenSky/Maps/L_Dev", f"Wrong settings for {path}")
            script = TESTS / (name + ".txt")
            require(settings["script"] == digest(script), f"Stale scenario {name}")
            require(re.fullmatch(r"[a-f0-9]{64}", data["binary"]), "Missing DLL digest")
            binaries.add((data["binary"], settings["engine"]))
            log = (path / "engine.log").read_text(encoding="utf-8-sig", errors="replace")
            info = re.findall(r"LogBrokenSky: Display: (BSWhere x=.*)", log)
            if tag in ("edges", "smoke"):
                mounts = [re.search(r"mount=(\w+)", line)[1] for line in info]
                expected = (["none", "none", "RidingHorse", "none"] if tag == "smoke"
                            else ["RidingHorse", "none", "none"])
                require(mounts == expected, f"{path.name} mount sequence {mounts}")
            if tag == "smoke":
                require(info[0].split(" z=")[0] != info[1].split(" z=")[0], "Hero did not move")
                print(path.name, "movement and mount state verified")
                continue
            commands = [line.split(maxsplit=1)[1] for line in script.read_text(encoding="utf-8").splitlines()
                        if line.strip() and not line.startswith("#")]
            expected = [cmd for cmd in commands if cmd.startswith(("BSUIExpect ", "BSKeysExpectShown "))]
            actual = re.findall(r"Display: ((?:BSUIExpect|BSKeysExpectShown) [^\r\n]+): yes", log)
            require(actual == expected, f"{path.name} unexpected assertion sequence {actual}")
            clicks = [cmd.split()[1] for cmd in commands if cmd.startswith("BSUIClick ")]
            taken = re.findall(r"Display: BSUIClick: (\w+) at .*?taken by a widget", log)
            require(taken == clicks, f"{path.name} clicks taken {taken}, expected {clicks}")
            gaps = check_layout(log, size, 6 if tag == "fit" else 1)
            print(path.name, "menu clearance from travel bar (px)", gaps)
    require(len(binaries) == 1, "The DLL or engine changed between runs")
    binary, engine = binaries.pop()
    print("DLL", binary, "engine", engine)
    print("MRV_PASS hud")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    audit(parser.parse_args().folder)
