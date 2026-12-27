"""Exercise the local Caldeira workshop without opening a network listener."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile

from playwright.sync_api import sync_playwright
from review import build

HERE = Path(__file__).resolve().parent
SRC = HERE.parents[1] / "server/caldera"
sys.path.insert(0, str(SRC))
from caldera import Realm

ORIGIN = "http://workshop.test"


def capture(out, realm, browser):
    page = browser.new_page(viewport={"width": 1280, "height": 1800})
    page.set_default_timeout(5000)
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))

    def route(request):
        url = request.request.url
        if url in (ORIGIN + "/language.js", ORIGIN + "/guide.js", ORIGIN + "/guide.css"):
            return request.fulfill(path=SRC / url.rsplit("/", 1)[1])
        if url == ORIGIN + "/api":
            return request.fulfill(json=realm.call(**request.request.post_data_json))
        if url in (ORIGIN + "/", ORIGIN + "/bosses"):
            return request.fulfill(path=SRC / ("index.html" if url.endswith("/") else "bosses.html"))
        request.abort()

    page.route("**/*", route)
    find = page.locator
    states = []

    def snap(name):
        page.mouse.move(1, 1)
        page.evaluate("window.scrollTo(0,0)")
        page.screenshot(path=out / (name + ".png"), full_page=False)
        if errors:
            raise RuntimeError(errors)

    def state():
        snapshot = realm.snapshot()
        states.append(dict(version=realm.version, cap=realm.cap,
                           minutes=realm.plan["time_limit_minutes"],
                           x=realm.plan["levels"][0]["markers"][4]["x"],
                           hp=realm.profiles[-1]["base_hp"],
                           digest=hashlib.sha256(json.dumps(snapshot, sort_keys=True).encode()).hexdigest()))

    def confirm():
        find('#decision [value="yes"]').click()

    page.goto(ORIGIN + "/#rank")
    page.get_by_text("Caldeira courtyard", exact=False).first.wait_for()
    snap("locked")
    find("#pw").fill(realm.admin)
    find("#auth button").click()
    find("#settings").wait_for()
    if find("#pw").input_value():
        raise ValueError("Password field was not cleared")
    state()
    snap("instance1")
    find("#target").select_option("4")
    box = find("#map").bounding_box()
    page.mouse.click(box["x"] + box["width"] * 29.5 / 48, box["y"] + box["height"] * 7.5 / 48)
    page.get_by_text("Draft updated at 29, 7", exact=False).wait_for()
    find("#cap").fill("3")
    find("#minutes").fill("20")
    page.get_by_text("Apply revision").click()
    confirm()
    page.get_by_text("Version 2 saved").wait_for()
    state()
    snap("instance2")
    find("#access a").click()
    find("#apply").wait_for()
    snap("boss2")
    find("#stats input").first.fill("780")
    find("#apply").click()
    confirm()
    page.get_by_text("Local administration · V3", exact=False).wait_for()
    page.reload()
    find("#apply").wait_for()
    if find("#stats input").first.input_value() != "780":
        raise ValueError("Boss change did not survive reload")
    state()
    snap("boss3")
    page.goto(ORIGIN + "/#rank")
    find("#settings").wait_for()
    find("#versions").select_option("1")
    find("#rollback").click()
    confirm()
    page.get_by_text("Version 4 saved").wait_for()
    state()
    snap("instance4")
    find("#access a").click()
    find("#apply").wait_for()
    snap("boss4")
    if states[0]["digest"] != states[-1]["digest"]:
        raise ValueError("Restored configuration differs")
    (out / "states.json").write_text(json.dumps(states, indent=2), encoding="utf8")


def export(out):
    for key, names, labels, title, note in [
        ("instance", ("instance1", "instance2"), ("V1", "V2"), "Instance et positions",
         "Le gardien passe de (23, 7) à (29, 7). Le groupe passe de 5 à 3 places et le délai de 15 à 20 minutes."),
        ("boss", ("boss2", "boss3"), ("V2", "V3"), "Gardien du Cœur creux",
         "Les PV de base passent de 500 à 780. Le profil a été relu après rechargement."),
        ("retour", ("boss3", "boss4"), ("V3", "V4"), "Restauration du profil",
         "La restauration de V1 crée V4. La configuration complète retrouve son empreinte initiale.")]:
        build(*(out / (n+".png") for n in names), out / key, labels, title, note)


if __name__ == "__main__":
    out = Path(sys.argv[1]).resolve()
    out.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory() as tmp, sync_playwright() as p:
        realm = Realm(Path(tmp) / "demo.sqlite3")
        try:
            browser = p.chromium.launch(channel="msedge", headless=True, args=["--disable-gpu"])
            capture(out, realm, browser)
            browser.close()
        finally:
            realm.history.close()
    export(out)

    from atelier_page import render
    render(out)
