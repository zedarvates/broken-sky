"""Run a trusted, timed Broken Sky scenario in a fresh Unreal user directory."""
import argparse
import hashlib
import html
import json
import os
from pathlib import Path
import re
import subprocess
import uuid

from PIL import Image, ImageChops
from review import build

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
GAME = ROOT / "game"
SHOTS = Path("user/Saved/Tests")


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def expected(script):
    names, commands = [], []
    for line in script.read_text("utf-8-sig").splitlines():
        line = line.strip()
        if line.startswith("#!"):
            raise ValueError("Launcher directives require the dedicated scenario runner")
        if not line or line.startswith("#"):
            continue
        time, command = line.split(maxsplit=1)
        if not re.fullmatch(r"\d+(?:\.\d+)?", time):
            raise ValueError(line)
        commands.append(command)
        if command.split()[0].lower() == "shot":
            match = re.fullmatch(r"shot ([A-Za-z0-9_-]+)", command)
            if not match or match[1].lower() in [n.lower() for n in names]:
                raise ValueError(f"Unsafe or duplicate shot: {command}")
            names.append(match[1])
    if not names or commands[-1:] != ["quit"] or "quit" in commands[:-1]:
        raise ValueError("Require named shots and one final quit")
    return names


def inspect_run(folder, code, size):
    names = expected(folder / "scenario.txt")
    log = (folder / "engine.log").read_text("utf-8-sig", errors="replace")
    errors = [line for line in log.splitlines() if re.search(
        r"Error:|Couldn't spawn Pawn|SpawnActor failed because of collision .*BSHeroCharacter|"
        r"this part of the script has failed|Fatal error|Assertion failed|Ensure condition failed", line, re.I)]
    steps = re.findall(r"LogBrokenSky: Display: BSTest [\d.]+: (.+)", log)
    actual = [s[5:].strip() for s in steps if s.startswith("shot ")]
    if code or errors or steps[-1:] != ["quit"] or actual != names:
        raise ValueError(f"Exit {code}, last step {steps[-1:]}, shots {actual}, errors {errors[:2]}")
    if {p.name for p in (folder / SHOTS).glob("*.png")} != {n + ".png" for n in names}:
        raise ValueError("Unexpected or missing PNG")
    for name in names:
        path = folder / SHOTS / (name + ".png")
        with Image.open(path) as im:
            if im.format != "PNG" or im.n_frames != 1 or list(im.size) != list(size):
                raise ValueError(f"Invalid format or resolution: {name} {im.size}")
            im.verify()
        with Image.open(path) as im:
            if im.convert("RGB").getcolors(1) is not None:
                raise ValueError(f"Blank frame: {name}")
    return names


def record(folder, code, settings, revision, note, binary):
    names = inspect_run(folder, code, settings["size"])
    paths = [Path("scenario.txt"), Path("engine.log")] + [SHOTS / (n+".png") for n in names]
    data = dict(settings=settings, revision=revision, note=note, binary=binary, exit=code,
                files={str(p): digest(folder / p) for p in paths})
    with (folder / "run.json").open("x", encoding="utf8") as f:
        json.dump(data, f, indent=2)
    return data


def verify(folder):
    data = json.loads((folder / "run.json").read_text("utf8"))
    if data["settings"]["mode"] == "Unreal":
        if (folder / "exit.txt").read_text() != "0" or digest(folder / "scenario.txt") != data["settings"]["script"]:
            raise ValueError("Exit or scenario changed")
    names = inspect_run(folder, data["exit"], data["settings"]["size"])
    paths = [Path("scenario.txt"), Path("engine.log")] + [SHOTS / (n+".png") for n in names]
    if data["files"] != {str(p): digest(folder / p) for p in paths}:
        raise ValueError("Recorded evidence changed")
    return data


def launch(args):
    if not re.fullmatch(r"/Game/[A-Za-z0-9_/]+", args.map) or min(args.width, args.height) <= 0:
        raise ValueError("Invalid map or resolution")
    script = (GAME / args.test).resolve()
    if not script.is_relative_to((GAME / "Tools/Tests").resolve()) or script.suffix != ".txt":
        raise ValueError("Use a trusted Tools/Tests/*.txt file")
    expected(script)
    engine = Path(os.environ["BROKEN_SKY_ENGINE"]) / "Engine"
    exe = engine / "Binaries/Win64/UnrealEditor.exe"
    dll = GAME / "Binaries/Win64/UnrealEditor-BrokenSky.dll"
    binary = digest(dll)
    settings = dict(size=[args.width, args.height], map=args.map, script=digest(script),
                    engine=json.loads((engine / "Build/Build.version").read_text("utf-8-sig"))["Changelist"],
                    mode="Unreal")
    out = args.out.resolve()
    if args.base:
        if out.is_relative_to(args.base.resolve()):
            raise ValueError("Keep milestones outside the baseline")
        if verify(args.base)["settings"] != settings:
            raise ValueError("Baseline settings differ")
    out.mkdir(parents=True, exist_ok=False)
    (out / SHOTS).mkdir(parents=True)
    (out / "scenario.txt").write_bytes(script.read_bytes())
    if digest(out / "scenario.txt") != settings["script"]:
        raise ValueError("Scenario changed during preparation")
    slot = "Test_Visual_" + uuid.uuid4().hex
    # Standalone -game has no editor widget registry or texture authoring tools. Leave editor sessions unchanged.
    cmd = [str(exe), str(GAME / "BrokenSky.uproject"), args.map, "-game", "-ini:Engine:[ConsoleVariables]:TEDS.Enable=0", "-DisablePlugins=AllToolsets,TextureGraphToolset,TextureGraph", "-windowed",
           f"-ResX={args.width}", f"-ResY={args.height}", "-nosplash", "-unattended",
           f"-BSTest={out / 'scenario.txt'}", f"-abslog={out / 'engine.log'}",
           f"-UserDir={(out / 'user').as_posix()}/", f"-BSSaveSlot={slot}", "-Multiprocess",
           "-MultiprocessSaveConfig", "-nosound", "-NoLoadingScreen"]
    code = subprocess.run(cmd, timeout=240, cwd=GAME).returncode
    (out / "exit.txt").write_text(str(code))
    if digest(dll) != binary:
        raise ValueError("Game binary changed during capture")
    record(out, code, settings, args.revision, args.note, binary)
    print("script ran to its end: True | exit 0 | errors 0 | shots", expected(script))
    if args.base:
        compare(args.base, out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--base", type=Path)
    parser.add_argument("--revision", required=True)
    parser.add_argument("--note", required=True)
    parser.add_argument("--test", default="Tools/Tests/smoke.txt")
    parser.add_argument("--map", default="/Game/BrokenSky/Maps/L_Dev")
    parser.add_argument("--width", type=int, default=1280)
    parser.add_argument("--height", type=int, default=720)
    launch(parser.parse_args())


def compare(base, current):
    left, right = verify(base), verify(current)
    if base.resolve() == current.resolve() or left["settings"] != right["settings"]:
        raise ValueError("Require separate runs with matching settings")
    report = current / "report"
    report.mkdir()
    (report / "runs.json").write_text(json.dumps(
        [dict(manifest=digest(path / "run.json"), **data)
         for path, data in ((base, left), (current, right))], indent=2), encoding="utf8")
    rows = []
    labels = [left["revision"], right["revision"]]
    for name in expected(current / "scenario.txt"):
        files = [p / SHOTS / (name + ".png") for p in (base, current)]
        build(*files, report / name, labels, name, right["note"])
        with Image.open(files[0]) as a, Image.open(files[1]) as b:
            diff = ImageChops.difference(a.convert("RGB"), b.convert("RGB"))
            red, green, blue = diff.split()
            mask = ImageChops.lighter(ImageChops.lighter(red, green), blue)
            changed = a.width * a.height - mask.histogram()[0]
        animation = (f' · <a href="{name}/change.webp">WebP</a>' if changed else " · vues identiques")
        rows.append(f'<section><h2><a href="{name}/index.html">{name}</a></h2>'
                    f'{changed} pixels différents{animation}'
                    f'<a href="{name}/pair.png"><img alt="{name} avant et après" src="{name}/pair.png"></a></section>')
    settings = right["settings"]
    scope = "Même binaire de jeu" if left["binary"] == right["binary"] else "Binaires de jeu différents"
    (report / "PROMPTS.md").write_bytes((HERE / "PROMPTS.md").read_bytes())
    summary = f"""<!doctype html><html lang="fr"><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Broken Sky · Bilan</title><style>
body{{background:#101922;color:#edf3f7;margin:4vw auto;max-width:1220px;padding:0 4vw;font:17px/1.5 system-ui}}
a,header{{color:#94efdb}}img{{display:block;width:100%;margin:1em 0}}section{{margin-top:3em;border-top:1px solid #405461}}
</style><header>BROKEN SKY　 /　 {html.escape(settings['mode'])}　 /　 {len(rows)} vues par passage</header>
<h1>{html.escape(labels[0])} → {html.escape(labels[1])}</h1>
<p>{html.escape(settings['map'])} · {settings['size'][0]} × {settings['size'][1]} · {scope}</p>
<p>{html.escape(right['note'])}</p>
<p>Deux journaux contrôlés · aucune erreur détectée · fin de scénario confirmée.
Les écarts RVB incluent les mouvements et les variations de lumière. Inspection visuelle distincte.</p>
<a href="PROMPTS.md">Prompts Ultimate Odycer</a>{''.join(rows)}</html>"""
    (report / "index.html").write_text(summary, encoding="utf8")
    from bilingual import localize
    (report / "PROMPTS_FR.md").write_bytes((HERE / "PROMPTS_FR.md").read_bytes())
    localize(report / "index.html")


if __name__ == "__main__":
    main()
