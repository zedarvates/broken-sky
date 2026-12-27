"""Browser checks for English-first reports and the offline Caldeira editor."""
import io
import tempfile
import unittest
from pathlib import Path
from PIL import Image
from playwright.sync_api import sync_playwright
from review import build


class Languages(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.driver = sync_playwright().start()
        cls.addClassCleanup(cls.driver.stop)
        cls.browser = cls.driver.chromium.launch(channel="msedge", headless=True,
                                                 args=["--disable-gpu"])
        cls.addClassCleanup(cls.browser.close)

    def setUp(self):
        self.page = self.browser.new_page(offline=True, locale="fr-FR")
        self.addCleanup(self.page.close)
        self.page.set_default_timeout(4000)
        self.errors = []
        self.page.on("pageerror", lambda e: self.errors.append(str(e)))

    def tearDown(self):
        self.assertFalse(self.errors)

    def test_report(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            still = root / "test.png"
            Image.new("RGB", (240, 100), "green").save(still)
            build(still, still, root/"report", ["A", "B"], "Demo", "<local>")
            page = self.page
            page.goto((root/"report/index.html").as_uri())
            self.assertIn("Identical RGB images.", page.locator("body").inner_text())
            page.locator('button[lang="fr"]').click()
            page.reload()
            self.assertIn("Images identiques en RVB.", page.locator("body").inner_text())
            page.locator('button[lang="en"]').click()
            self.assertEqual(page.locator("html").get_attribute("lang"), "en")

    def test_workshop(self):
        page = self.page
        src = Path(__file__).resolve().parents[2] / "server/caldera"
        page.goto((src/"index.html").as_uri())
        self.assertEqual(page.locator("h1").inner_text(), "Caldeira of the Three Seals")
        page.get_by_text("Play solo", exact=True).click()
        page.locator('.language button[lang="fr"]').click()
        page.get_by_text("Atelier hors ligne", exact=True).click()
        self.assertEqual(page.locator("h1").inner_text(), "Atelier des boss")
        page.locator("#stats input").first.fill("689")
        page.locator('.language button[lang="en"]').click()
        self.assertEqual(page.locator("#stats input").first.input_value(), "689")
        self.assertEqual(page.locator("#name").input_value(), "Hollow Heart Guardian")
        self.assertEqual(page.evaluate("current().name"), "Gardien du Cœur creux")
        page.locator("#name").fill("Test boss")
        page.locator('.language button[lang="fr"]').click()
        self.assertEqual(page.locator("#name").input_value(), "Test boss")
        page.locator('.language button[lang="en"]').click()
        page.locator(".pattern").first.click()
        self.assertIn("Step outside the area to dodge.", page.locator("#zoneInfo").inner_text())

    def test_guide_keeps_drafts_and_isolates_keys(self):
        page = self.page
        src = Path(__file__).resolve().parents[2] / "server/caldera"
        # Never touch the operator's clipboard during a test.
        page.add_init_script("""Object.defineProperty(navigator, 'clipboard', {
            value: {writeText: async value => { window.copied = value }}
        })""")
        page.goto((src/"index.html").as_uri())
        self.assertEqual(page.locator("#guide-open").inner_text(), "Before & after")
        page.get_by_text("Play solo", exact=True).click()
        page.locator("#guide-open").click()
        self.assertIn("Long Look", page.locator("#guide-title").inner_text())
        page.keyboard.press("ArrowUp")
        self.assertEqual(page.evaluate("route"), [])
        self.assertEqual(page.evaluate("state.pos.Solo"), [23, 44])
        prompts = set()
        for key in ("gate", "instance", "boss", "retour"):
            page.locator(f'#guide [data-page="{key}"]').click()
            page.locator("#guide-copy").click()
            prompt = page.locator("#guide textarea").input_value()
            self.assertEqual(page.evaluate("window.copied"), prompt)
            self.assertIn("do not deploy", prompt)
            prompts.add(prompt)
        self.assertEqual(len(prompts), 4)
        page.keyboard.press("Escape")
        self.assertTrue(page.locator("#guide").is_hidden())
        page.locator('.language button[lang="fr"]').click()
        page.get_by_text("Atelier hors ligne", exact=True).click()
        page.locator("#stats input").first.fill("689")
        page.evaluate("() => { navigator.clipboard.writeText = async () => { throw Error() } }")
        page.get_by_text("Avant / après", exact=True).click()
        self.assertIn("56 %", page.locator("#guide-title").inner_text())
        page.locator("#guide-copy").click()
        self.assertTrue(page.locator("#guide textarea").is_visible())
        self.assertIn("ne déploie rien", page.evaluate("window.getSelection().toString()"))
        page.locator("#guide-close").click()
        self.assertEqual(page.locator("#stats input").first.input_value(), "689")

    def test_guide_media_and_missing_files(self):
        page = self.page
        root = Path(__file__).resolve().parents[2] / "server/caldera"
        # Use a fixture so a fresh clone needs no private screenshots.
        fixture = io.BytesIO()
        Image.new("RGB", (20, 10), "green").save(fixture, "PNG")

        def serve(route):
            name = route.request.url.removeprefix("http://workshop.test/")
            if name in ("bosses.html", "language.js", "guide.css", "guide.js"):
                return route.fulfill(path=root/name)
            if name in ("guide-media/boss2-boss.png", "guide-media/boss3-boss.png",
                        "guide-media/boss.webp"):
                return route.fulfill(body=fixture.getvalue(), content_type="image/png")
            return route.fulfill(status=404)

        page.route("**/*", serve)
        page.goto("http://workshop.test/bosses.html")
        page.locator("#guide-open").click()
        page.wait_for_function("document.querySelectorAll('#guide img').length === 2")
        page.locator("#guide-motion").click()
        page.wait_for_function("document.querySelector('#guide img')?.naturalWidth === 20")
        self.assertEqual(page.locator("#guide img").get_attribute("src"), "guide-media/boss.webp")
        page.locator("#guide-motion").click()
        self.assertEqual(page.locator("#guide img").count(), 2)
        page.locator('#guide [data-page="instance"]').click()
        page.locator("#guide-missing").wait_for()
        self.assertTrue(page.locator("#guide-motion").is_hidden())
        self.assertIn("(29, 7)", page.locator("#guide-shots").inner_text())
        self.assertTrue(page.locator("#guide-copy").is_visible())

