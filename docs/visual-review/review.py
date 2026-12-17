"""Build a local comparison from two recorded player views."""
import argparse
import hashlib
import html
import json
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw


def build(before, after, out, labels, scene, note):
    frames, records = [], []
    for path, label in zip((before, after), labels):
        with Image.open(path) as source:
            if source.n_frames != 1:
                raise ValueError("Select one still per revision")
            frame = source.convert("RGB")
        frames.append(frame)
        records.append(dict(revision=label, sha256=hashlib.sha256(path.read_bytes()).hexdigest()))
    a, b = frames
    if a.size != b.size:
        raise ValueError("Different capture sizes. Repeat at the same resolution.")
    w, h = a.size
    changed = bool(ImageChops.difference(a, b).getbbox())
    out.mkdir(parents=True, exist_ok=False)
    cards = []
    for name, frame in zip(("Base", "Candidate"), frames):
        frame.save(out / (name.lower() + ".png"))
        card = Image.new("RGB", (w, h + 30), "#101922")
        card.paste(frame, (0, 30))
        ImageDraw.Draw(card).text((10, 8), name, fill="#94efdb")
        cards.append(card)
    sheet = Image.new("RGB", (2*w, h+30))
    sheet.paste(cards[0])
    sheet.paste(cards[1], (w, 0))
    sheet.save(out / "pair.png")
    if changed:
        cards[0].save(out / "change.webp", save_all=True, append_images=cards[1:],
                      duration=1600, loop=0, lossless=True)
    data = dict(scene=scene, note=note, sources=records, size=a.size, changed=changed)
    (out / "record.json").write_text(json.dumps(data, indent=2), encoding="utf-8")
    title, left, right, detail = map(html.escape, (scene, *labels, note))
    toggle = ('<details><summary>Animation · 1,6 s par vue</summary>'
              '<img src="change.webp" alt="Alternance base et variante"></details>'
              if changed else "<p>Images identiques en RVB.</p>")
    (out / "index.html").write_text(f"""<!doctype html><html lang="fr"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title}</title><style>
body{{margin:5vw auto;padding:0 4vw;max-width:1180px;background:#101922;color:#edf3f7;font:17px/1.5 system-ui}}
a,summary,header{{color:#94efdb}}summary{{cursor:pointer}}img{{display:block;width:100%;margin:1em auto}}
details img{{max-width:{w}px}}p{{max-width:85ch}}h1{{line-height:1.15}}details{{margin:2em 0}}
</style><header>BROKEN SKY　 /　 {w} × {h}</header><h1>{title}</h1>
<a href="base.png">Base · {left}</a>　 →　 <a href="candidate.png">Variante · {right}</a>
<img src="pair.png" alt="Base à gauche et variante à droite"><p>{detail}</p>
{toggle}<a href="record.json">Sources et empreintes SHA-256</a></html>""", encoding="utf-8")
    from bilingual import localize
    localize(out / "index.html")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("before", "after", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--revisions", nargs=2, required=True)
    parser.add_argument("--scene", required=True)
    parser.add_argument("--note", required=True)
    args = parser.parse_args()
    build(args.before, args.after, args.out, args.revisions, args.scene, args.note)
