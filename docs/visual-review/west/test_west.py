"""Verify the offline West Field archive and its interactive bilingual reader."""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile

from PIL import Image, ImageChops
from playwright.sync_api import sync_playwright


def same(a, b):
    assert a.size == b.size and not ImageChops.difference(a.convert("RGB"), b.convert("RGB")).getbbox()


def archive(site, book):
    locked = json.loads(Path(__file__).with_name("chapters.json").read_text("utf8"))
    assert book["sources"] == locked["sources"]
    assert len(book["chapters"]) == len(locked["chapters"]) >= 10
    friends = next(c for c in book["chapters"] if c["id"] == "friends")
    assert friends["timeline"] and len(friends["steps"]) == 7
    seen = set()
    pairs = 0
    for c, expected in zip(book["chapters"], locked["chapters"]):
        folder = site / c["id"]
        shots = []
        for shot in c["shots"]:
            path = site / shot.pop("file")
            assert hashlib.sha256(path.read_bytes()).hexdigest() == locked["sources"][shot["source"]]
            seen.add(shot["source"])
            with Image.open(path) as im:
                shots.append(im.convert("RGB"))
        assert c == expected
        for lang in ("en", "fr"):
            assert c["prompt"][lang] in (site / (lang + ".md")).read_text("utf8")
        assert len(shots) >= 2
        if "steps" in c:
            assert len(shots) == 2 * len(c["steps"])
        for j in range(len(c.get("steps", [None]))):
            step = folder / str(j) if j else folder
            with Image.open(step / "pair.png") as sheet, Image.open(step / "change.webp") as animation:
                w, h = shots[0].size
                assert sheet.size == (2*w, h) and animation.n_frames == 2
                for i, original in enumerate(shots[2*j:2*j+2]):
                    same(original, sheet.crop((i*w, 0, (i+1)*w, h)))
                    animation.seek(i)
                    same(original, animation)
            pairs += 1
        if "focus" in c:
            with Image.open(folder / "panels.webp") as animation:
                assert animation.n_frames == len(c["steps"])
                for j in range(animation.n_frames):
                    animation.seek(j)
                    step = folder / str(j) if j else folder
                    with Image.open(step / "panels.png") as panels:
                        same(panels, animation)
                        w, h = panels.width // 2, panels.height
                        for k in (0, 1):
                            same(shots[2*j+k].crop(c["focus"]), panels.crop((k*w, 0, (k+1)*w, h)))
        if c.get("timeline"):
            with Image.open(folder / "timeline.webp") as animation:
                assert animation.n_frames == len(c["steps"])
                for j in range(animation.n_frames):
                    animation.seek(j)
                    step = folder / str(j) if j else folder
                    with Image.open(step / "pair.png") as sheet:
                        same(sheet, animation)
    assert seen == set(locked["sources"]) and len(seen) >= 41
    with ZipFile(site.with_name(site.name + ".zip")) as bundle:
        assert sorted(bundle.namelist()) == sorted([*book["files"], "manifest.json"])
        for name in bundle.namelist():
            data = bundle.read(name)
            assert data == (site / name).read_bytes()
            if name != "manifest.json":
                assert hashlib.sha256(data).hexdigest() == book["files"][name]
    print(len(seen), "originals,", 2*pairs, "lossless animation frames,", pairs, "PNG pairs and ZIP verified")


def gallery(site, book, captures):
    errors = []
    with sync_playwright() as driver:
        browser = driver.chromium.launch(channel="msedge", headless=True, args=["--disable-gpu"])
        page = browser.new_page(offline=True, locale="fr-FR", viewport={"width": 1440, "height": 960})
        page.set_default_timeout(4500)
        page.on("pageerror", lambda exc: errors.append(str(exc)))
        page.on("requestfailed", lambda req: errors.append(req.url))
        # Never change the operator's clipboard during an automated test.
        page.add_init_script("""Object.defineProperty(navigator,'clipboard',
            {value:{writeText:async text=>{window.copied=text}}})""")
        page.goto((site / "index.html").as_uri())
        assert page.locator("html").get_attribute("lang") == "en"
        for lang in ("en", "fr"):
            page.locator(f'button[lang="{lang}"]').click()
            page.goto((site / "index.html").as_uri())
            assert page.locator("html").get_attribute("lang") == lang
            for i, c in enumerate(book["chapters"]):
                page.locator("nav button").nth(i).click()
                page.wait_for_function("s=>document.querySelector('h1').textContent===s", arg=c["title"][lang])
                for key in ("note", "limit"):
                    assert page.locator("#" + key).text_content() == c[key][lang]
                page.evaluate("Promise.all(Array.from(document.images, i=>i.decode()))")
                assert page.locator("figure").count() == (2 if c["shots"] else 0)
                if captures and lang == "fr":
                    page.screenshot(path=captures / (c["id"]+".jpg"), type="jpeg", full_page=True, quality=88)
                for width in (360, 1440):
                    page.set_viewport_size({"width":width, "height":960})
                    assert page.evaluate("document.documentElement.scrollWidth<=innerWidth")
                    if captures and width == 360 and lang == "fr" and not i:
                        page.screenshot(path=captures / "mobile.jpg", type="jpeg", full_page=True)
                page.locator("#copy").click()
                assert page.evaluate("window.copied").startswith(c["prompt"][lang])
                assert page.locator("#timeline").is_visible() == bool(c.get("timeline"))
                if "steps" in c:
                    for j, step in enumerate(c["steps"]):
                        page.locator("#steps button").nth(j).click()
                        page.evaluate("Promise.all(Array.from(document.images, i=>i.decode()))")
                        assert page.locator("#steps button[aria-pressed=true]").inner_text().endswith(step[lang])
                        for k in (0, 1):
                            assert page.locator("img").nth(k).get_attribute("src").endswith(c["shots"][2*j+k]["file"])
                        if captures and lang == "fr":
                            page.screenshot(path=captures / f"{c['id']}-{j}.jpg", type="jpeg", full_page=True)
                        if "focus" in c:
                            for index, suffix in [(2, "panels.png"), (3, "panels.webp")]:
                                page.locator("#modes button").nth(index).click()
                                page.evaluate("document.images[0].decode()")
                                assert page.locator("img").get_attribute("src").endswith(suffix)
                        page.locator("#modes button").nth(1).click()
                        page.evaluate("document.images[0].decode()")
                        assert page.locator("img").get_attribute("src").endswith(
                            c["id"] + (f"/{j}" if j else "") + "/change.webp")
                    page.locator("#steps button").first.click()
                for j, shot in enumerate(c["shots"][:2] if "steps" in c else c["shots"]):
                    page.locator("#stills button").nth(j).click()
                    assert page.locator("img").get_attribute("src").endswith(shot["file"])
                    page.evaluate("document.images[0].decode()")
                page.locator("#modes button").nth(1).click()
                assert page.locator("img").get_attribute("src").endswith(c["id"]+"/change.webp")
                page.evaluate("document.images[0].decode()")
                page.locator("#modes button").first.click()
                for href in page.locator("a[href]").evaluate_all("aa=>aa.map(a=>a.getAttribute('href'))"):
                    assert (site / href).is_file(), href
        page.goto((site / "index.html").as_uri()+"?lang=en#record")
        record = next(c for c in book["chapters"] if c["id"] == "record")
        assert page.locator("h1").text_content() == record["title"]["en"]
        browser.close()
    assert not errors, errors
    print(len(book["chapters"]), "chapters in EN and FR, desktop and mobile, language persistence, prompts and links verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("test", choices=["archive", "gallery"])
    parser.add_argument("site", type=Path)
    parser.add_argument("--captures", type=Path)
    args = parser.parse_args()
    book = json.loads((args.site / "manifest.json").read_text("utf8"))
    if args.test == "gallery":
        gallery(args.site, book, args.captures)
    else:
        archive(args.site, book)
    print("MRV_PASS", args.test)
