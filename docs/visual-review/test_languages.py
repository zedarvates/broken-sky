"""Browser checks for English-first reports and the offline Caldeira editor."""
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

