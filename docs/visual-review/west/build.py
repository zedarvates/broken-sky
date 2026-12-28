"""Rebuild the December field notes using the original, private capture folders."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
from zipfile import ZipFile

from PIL import Image, ImageChops

HERE = Path(__file__).resolve().parent


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def sources(roots, book):
    for key, entry in book["sources"].items():
        group, name = key.split("/", 1)
        root = roots[group].resolve(strict=True)
        path = (root / name).resolve(strict=True)
        if not path.is_relative_to(root) or digest(path) != entry:
            raise ValueError(f"Unverified capture: {key}")
        yield key, path


def compare(pair, folder):
    left, right = pair
    if left.size != right.size or not ImageChops.difference(left, right).getbbox():
        raise ValueError("Expected distinct stills of equal size")
    width, height = left.size
    sheet = Image.new("RGB", (width * 2, height))
    sheet.paste(left)
    sheet.paste(right, (width, 0))
    sheet.save(folder / "pair.png", compress_level=2)
    left.save(folder / "change.webp", save_all=True, append_images=[right],
              lossless=True, method=2, duration=2200, loop=0)
    return sheet


def build(out, roots):
    book = json.loads((HERE / "chapters.json").read_text("utf8"))
    inputs = dict(sources(roots, book))
    archive = out.with_name(out.name + ".zip")
    if archive.exists():
        raise FileExistsError(archive)
    out.mkdir(parents=True, exist_ok=False)
    for chapter in book["chapters"]:
        if not chapter["shots"]:
            continue
        folder = out / chapter["id"]
        folder.mkdir()
        views = []
        for i, shot in enumerate(chapter["shots"]):
            key = shot["source"]
            src = inputs[key]
            copy = folder / (str(i) + src.suffix)
            shutil.copyfile(src, copy)
            if digest(copy) != book["sources"][key]:
                raise ValueError(f"Changed during copy: {key}")
            shot["file"] = copy.relative_to(out).as_posix()
            with Image.open(copy) as image:
                if image.n_frames != 1 or image.size not in {(1280, 720), (1600, 900)}:
                    raise ValueError(key)
                views.append(image.convert("RGB"))
        if any(view.size != views[0].size for view in views):
            raise ValueError(folder.name)
        if "steps" in chapter and len(views) != len(chapter["steps"]) * 2:
            raise ValueError(f"{folder.name} needs two views per step")
        sequence = []
        details = []
        for i in range(len(chapter.get("steps", [None]))):
            step = folder / str(i) if i else folder
            step.mkdir(exist_ok=True)
            sheet = compare(views[2*i:2*i+2], step)
            if chapter.get("timeline"):
                sequence.append(sheet)
            if "focus" in chapter:
                box = chapter["focus"]
                width, height = box[2]-box[0], box[3]-box[1]
                panels = Image.new("RGB", (2*width, height))
                for side in range(2):
                    panels.paste(views[2*i+side].crop(box), (side*width, 0))
                panels.save(step / "panels.png")
                details.append(panels)
        if details:
            details[0].save(folder / "panels.webp", save_all=True, append_images=details[1:],
                            lossless=True, method=2, duration=2400, loop=0)
        if sequence:
            sequence[0].save(folder / "timeline.webp", save_all=True, append_images=sequence[1:],
                             lossless=True, method=2, duration=2400, loop=0)
    template = (HERE / "gallery.html").read_text("utf8")
    payload = json.dumps(book["chapters"], ensure_ascii=False).replace("<", "\\u003c")
    (out / "index.html").write_text(template.replace("__CHAPTERS__", payload), encoding="utf8")
    for lang in ("en", "fr"):
        lines = ["# Broken Sky · 28.12.2026"]
        for item in book["chapters"]:
            metrics = [f"- {en if lang == 'en' else fr} · {value}"
                       for value, en, fr in item.get("metrics", [])]
            lines += ["", "## " + item["title"][lang], "", item["ref"], "",
                      item["note"][lang], "", *metrics, "", item["limit"][lang], "",
                      "```text", item["prompt"][lang], "```"]
        (out / f"{lang}.md").write_text("\n".join(lines) + "\n", encoding="utf8")
    book["files"] = {p.relative_to(out).as_posix(): digest(p)
                     for p in sorted(out.rglob("*")) if p.is_file()}
    (out / "manifest.json").write_text(json.dumps(book, ensure_ascii=False, indent=2), encoding="utf8")
    with ZipFile(archive, "x") as bundle:
        for path in sorted(out.rglob("*")):
            if path.is_file():
                bundle.write(path, path.relative_to(out))
    print(len(inputs), "stills,", len(book["chapters"]), "chapters,", archive.stat().st_size, "bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    for group in ("session", "evening", "atlas", "friends", "bag"):
        parser.add_argument("--" + group, type=Path, required=True)
    args = vars(parser.parse_args())
    args["media"] = HERE.parents[1] / "media/odycer"
    build(args.pop("out"), args)
