"""Recheck both run archives and the exported lossless images without launching UE."""
import argparse
import json
from pathlib import Path
from PIL import Image, ImageChops
from pipeline import SHOTS, expected, verify, digest


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def audit(base, current):
    first, second = verify(base), verify(current)
    require(base.resolve() != current.resolve(), "Same run")
    require(first["settings"] == second["settings"], "Different scenarios")
    report = current / "report"
    runs = json.loads((report / "runs.json").read_text("utf8"))
    require(runs == [dict(manifest=digest(path / "run.json"), **data)
                     for path, data in ((base, first), (current, second))], "Run metadata changed")
    page = (report / "index.html").read_text("utf8")
    require('href="PROMPTS.md"' in page and (report / "PROMPTS.md").stat().st_size, "Missing prompts")
    names = expected(current / "scenario.txt")
    for name in names:
        folder = report / name
        require(f'href="{name}/index.html"' in page and (folder / "index.html").is_file(), name)
        files = [p / SHOTS / (name + ".png") for p in (base, current)]
        record = json.loads((folder / "record.json").read_text("utf8"))
        require([item["sha256"] for item in record["sources"]] == [digest(p) for p in files], name)
        frames = []
        for path in files:
            with Image.open(path) as source:
                frames.append(source.convert("RGB"))
        w, h = frames[0].size
        changed = bool(ImageChops.difference(*frames).getbbox())
        webp = folder / "change.webp"
        require(changed == record["changed"] == webp.exists(), name)
        with Image.open(folder / "pair.png") as pair:
            require(pair.size == (2*w, h+30), name)
            for i, frame in enumerate(frames):
                crop = pair.crop((i*w, 30, (i+1)*w, h+30))
                require(crop.convert("RGB").tobytes() == frame.tobytes(), name)
                with Image.open(folder / ("base.png", "candidate.png")[i]) as full:
                    require(full.size == frame.size and full.convert("RGB").tobytes() == frame.tobytes(), name)
        if changed:
            with Image.open(webp) as animation:
                require(animation.n_frames == 2 and animation.size == (w, h+30), name)
                for i, frame in enumerate(frames):
                    animation.seek(i)
                    pixels = animation.convert("RGB").crop((0, 30, w, h+30))
                    require(pixels.tobytes() == frame.tobytes(), name)
        print(name, "verified", "animated" if changed else "identical")
    return first, second


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("base", type=Path)
    parser.add_argument("current", type=Path)
    parser.add_argument("--smoke", action="store_true")
    args = parser.parse_args()
    a, b = audit(args.base, args.current)
    if args.smoke:
        from pipeline import GAME
        for data in (a, b):
            require(data["settings"]["mode"] == "Unreal", "Synthetic input")
            require(data["files"]["scenario.txt"] == digest(GAME / "Tools/Tests/smoke.txt"), "Wrong script")
        print("MRV_PASS smoke")
