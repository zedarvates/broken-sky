"""Run with Python, Beautiful Soup, Playwright and Edge. No game or server required."""
import json
import re
from collections import Counter
from pathlib import Path
import unittest

from bs4 import BeautifulSoup

ROOT = Path(__file__).resolve().parents[3]
WIKI = ROOT / "wiki"
TESTS = Path(__file__).parent
ARTICLE = WIKI / "pages/qa.html"


def index(name):
    data = (WIKI / name).read_text(encoding="utf-8")
    return json.loads(data.split("=", 1)[1].strip().removesuffix(";"))


class Structure(unittest.TestCase):
    def test_friends_actions_in_every_locale(self):
        source = ROOT / "game/Source/BrokenSky"
        panel = (source / "Net/BSOdycerFriends.cpp").read_text(encoding="utf-8")
        probe = (source / "UI/BSWestFriendsProbe.cpp").read_text(encoding="utf-8")
        labels = set(re.findall(r'BSLOC\("([^"]+)"\)', panel))
        actions = {"Close  [O]", "Add friend", "Accept", "Decline", "Join"}
        self.assertTrue(actions <= labels)
        self.assertNotIn("FBSText::GetLanguage().StartsWith", panel)
        self.assertIn("UI.Buttons.FindRef(FBSText::Tr(Action))", probe)
        for language in "ru es-ES pt-BR zh-Hans ja fr it de ko ar".split():
            with self.subTest(language=language):
                path = ROOT / "game/Content/Localization/Game" / language / "Game.archive"
                archive = json.loads(path.read_text(encoding="utf-16"))
                rows = next(ns["Children"] for ns in archive["Subnamespaces"] if ns["Namespace"] == "BS")
                translations = {row["Source"]["Text"]: row["Translation"]["Text"] for row in rows}
                self.assertTrue(all(translations[key].strip() for key in labels))
                self.assertEqual(len({translations[key] for key in actions}), len(actions))
                self.assertIn("[O]", translations["Close  [O]"])
                self.assertIn("[O]", translations["Friends  [O]  ·  Request waiting"])

    def test_localized_trade(self):
        palette = json.loads((ROOT / "game/Content/BrokenSky/Data/ui_tokens.json").read_text(encoding="utf-8"))
        panel = (ROOT / "game/Source/BrokenSky/UI/SBSHudP2PTrade.cpp").read_text(encoding="utf-8")
        for token in set(re.findall(r'TEXT\("((?:thread|gold)\.\d+)"\)', panel)):
            self.assertIn(token, palette["color"])
        article = ARTICLE.read_text(encoding="utf-8")
        languages = "ru es-ES pt-BR zh-Hans ja fr it de ko ar".split()
        shots = []
        for role, original in (("a", "fr"), ("b", "en")):
            name = f"qa_trade_languages_{role}.txt"
            self.assertIn(f"game/Tools/Tests/{name}", article)
            script = (TESTS / name).read_text(encoding="utf-8")
            stage = script.split("BSP2PTrade lock\n")[1].split("BSP2PTrade confirm")[0]
            self.assertEqual(re.findall(r"BSLanguageExpect (\S+)", stage), languages + [original])
            self.assertIn("BSP2PTradeExpect completed 1", script)
            shots.extend(re.findall(r"BSNetShot qa_locked_(\w+)", stage))
        self.assertEqual(shots, [lang.replace("-", "_") for lang in languages])

    def test_language_campaign(self):
        name = "qa_languages_live.txt"
        self.assertIn(f"game/Tools/Tests/{name}", ARTICLE.read_text(encoding="utf-8"))
        panel = ROOT / "game/Source/BrokenSky/Net/BSOdycerFriends.cpp"
        # These three shared labels already existed before the Friends batch.
        labels = set(re.findall(r'BSLOC\("([^"]+)"\)', panel.read_text(encoding="utf-8")))
        labels -= {"Accept", "Decline", "Offline"}
        self.assertEqual(len(labels), 24)
        languages = "ru es-ES pt-BR zh-Hans ja fr it de ko ar".split()
        lookups, shots, checks = [], [], []
        language = None
        for line in (TESTS / name).read_text(encoding="utf-8").splitlines():
            if not line or line.startswith("#"):
                continue
            _, command, *args = line.split()
            if command == "BSLanguage":
                language, = args
            elif command == "BSLanguageExpect":
                self.assertEqual(args, [language])
                checks.append(language)
            elif command == "BSTextLookup":
                key, translated = args
                self.assertEqual(translated, "1")
                lookups.append((language, key.replace("_", " ")))
            elif command == "shot":
                shots.append((language, args[0]))
        self.assertEqual(checks, languages * 3 + ["en"])
        self.assertEqual(Counter(lookups), Counter((lang, key) for lang in languages for key in labels))
        self.assertEqual(shots, [(lang, f"qa_{view}_{lang}") for view in ("offer", "journal", "bag")
                                 for lang in languages])

    def test_links_and_search(self):
        doc = BeautifulSoup(ARTICLE.read_bytes(), "html.parser")
        for tag in doc.select("[href], [src]"):
            href = tag.get("href") or tag["src"]
            if href.startswith("https://"):
                continue
            path, _, anchor = href.partition("#")
            target = ARTICLE.parent / path.split("?")[0] if path else ARTICLE
            self.assertTrue(target.is_file(), href)
            if anchor and target.name != "index.html":
                self.assertIn(f'id="{anchor}"', target.read_text(encoding="utf-8"))
        section = next(s for s in index("nav-data.js")["sections"] if s["id"] == "tech")
        self.assertEqual(section["pages"][-1]["href"], "pages/qa.html")
        matches = [d for d in index("search-index.js") if d["id"] == "qa"]
        self.assertEqual(len(matches), 1)
        entry = matches[0]
        text = "".join(entry["text"])
        for anchor, offset, heading in entry["places"]:
            self.assertTrue(doc.find(id=anchor), anchor)
            self.assertTrue(text.startswith(heading, offset), heading)
        cases = doc.select("details[data-plans]")
        self.assertEqual(len({case["id"] for case in cases}), 18)
        self.assertIn("18 cases", (WIKI / "hub/tech.html").read_text(encoding="utf-8"))
        for case in cases:
            self.assertIn(case["id"], text)
            self.assertIn("Expected", case.get_text())

    def test_scenario_references(self):
        article = ARTICLE.read_text(encoding="utf-8")
        for name in ("hud_menu_fit", "qa_hud_edges", "qa_reward", "qa_reward_return", "qa_reward_fresh"):
            self.assertIn(f"game/Tools/Tests/{name}.txt", article)
        hud = BeautifulSoup(article, "html.parser").find(id="HUD-01").get_text()
        for resolution in ("1280 × 720", "1920 × 1080"):
            self.assertIn(resolution, hud)
        for label in ("online_fight", "online_quests", "online_p2p_trade"):
            self.assertIn(label, article)
            for role in "ab":
                self.assertTrue((TESTS / f"{label}_{role}.txt").is_file())
        smoke = (TESTS / "smoke.txt").read_text(encoding="utf-8")
        for t, shot in (("4.3", "walked"), ("9.1", "riding"), ("11.6", "jump")):
            self.assertRegex(smoke, rf"{t} shot smoke_0\d_{shot}")
            self.assertIn(t + " s", article)
        data = ROOT / "game/Content/BrokenSky/Data/quests.json"
        quests = json.loads(data.read_text(encoding="utf-8"))["quests"]
        reward = next(q["rewards"] for q in quests if q["id"] == "q_the_reeves_welcome")
        self.assertIn(f"{reward['xp']} XP, {reward['silver']} silver", article)
        self.assertEqual({i["item"]: i["count"] for i in reward["items"]},
                         {"it_reeves_badge": 1, "it_millwheel_loaf": 2})


class Browser(unittest.TestCase):
    def test_campaign_history(self):
        from playwright.sync_api import sync_playwright
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel="msedge", headless=True)
            page = browser.new_page(reduced_motion="reduce", offline=True)
            page.set_default_timeout(5000)
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            page.goto(ARTICLE.as_uri())

            def load(action, content):
                with page.expect_file_chooser() as picker:
                    page.click("#" + action)
                picker.value.set_files({"name": "run.json", "mimeType": "application/json",
                                        "buffer": json.dumps(content).encode()})

            def save(action):
                with page.expect_download() as download:
                    page.click("#" + action)
                return download.value.path().read_text(encoding="utf-8")

            page.select_option("#plan", "dev")
            page.fill("#build", "old")
            page.fill("#config", "L_Dev 720p")
            page.fill("#owner", "QA")
            result = page.locator("#DEV-01 [data-field=status]")
            note = page.locator("#DEV-01 [data-field=note]")
            note.fill("three captures · A")
            result.select_option("Pass")
            archive = json.loads(save("archive"))
            page.once("dialog", lambda dialog: dialog.accept())
            page.click("#reset")
            page.select_option("#plan", "dev")
            page.fill("#build", "new")
            page.fill("#config", "L_Dev 720p")
            load("compare", {**archive, "config": "different hardware"})
            page.locator("#notice").filter(has_text="Use the same plan").wait_for()
            self.assertTrue(page.is_hidden("#comparison"))
            load("compare", archive)
            page.locator("#comparison").wait_for()
            self.assertEqual(result.input_value(), "Untested")
            self.assertEqual(note.input_value(), "")
            result.select_option("Blocked")
            self.assertIn("0 possible regressions", page.inner_text("#changes"))
            result.select_option("Fail")
            self.assertIn("1 possible regression", page.inner_text("#changes"))
            page.reload()
            self.assertIn("Pass → Fail", save("export"))
            self.assertNotIn("baseline", json.loads(save("archive")))
            page.click("#detach")
            load("resume", {**archive, "results": {}})
            page.locator("#notice").filter(has_text="Invalid or incompatible").wait_for()
            self.assertEqual(result.input_value(), "Fail")
            page.once("dialog", lambda dialog: dialog.accept())
            load("resume", archive)
            page.get_by_text("Campaign restored", exact=False).wait_for()
            self.assertEqual(page.input_value("#build"), "old")
            self.assertEqual(note.input_value(), "three captures · A")
            self.assertEqual(page.inner_text("#verdict"), "Ready for review")
            prior_failure = json.loads(json.dumps(archive))
            prior_failure["build"] = "earlier"
            prior_failure["results"]["DEV-01"]["status"] = "Fail"
            load("compare", prior_failure)
            page.locator("#comparison").wait_for()
            self.assertIn("Fail → Pass", page.inner_text("#differences"))
            legacy = {**archive, "format": "broken-sky-qa/1", "plan": "solo"}
            del legacy["results"]["HUD-01"]
            page.once("dialog", lambda dialog: dialog.accept())
            load("resume", legacy)
            page.get_by_text("Campaign restored", exact=False).wait_for()
            self.assertEqual(page.locator("#HUD-01 [data-field=status]").input_value(), "Untested")
            self.assertEqual(page.inner_text("#verdict"), "Incomplete")
            self.assertEqual(errors, [])
            browser.close()

    def test_offline_campaign(self):
        from playwright.sync_api import sync_playwright
        with sync_playwright() as pw:
            browser = pw.chromium.launch(channel="msedge", headless=True)
            page = browser.new_page(reduced_motion="reduce", offline=True)
            page.set_default_timeout(5000)
            errors = []
            page.on("pageerror", lambda error: errors.append(str(error)))
            page.goto((WIKI / "index.html").as_uri() + "#hub/tech")
            frame = page.frame_locator("#reader")
            frame.locator('a.tile[href$="/qa.html"]').click()
            frame.locator("#sheet").wait_for()
            frame.locator(".pager .prev").click()
            frame.locator('.pager .next[href$="/qa.html"]').click()
            frame.locator("#sheet").wait_for()
            page.fill("#search", "QA-HUD-001")
            page.locator('#search-results a[href="#qa::qa-hud-001"]').first.click()
            frame.locator("#qa-hud-001").wait_for()
            page.fill("#search", "SAVE-01")
            page.locator('#search-results a[href="#qa::SAVE-01"]').click()
            frame.locator("#SAVE-01[open]").wait_for()
            self.assertEqual(frame.locator("#verdict").inner_text(), "Incomplete")
            page.goto(ARTICLE.as_uri())
            for plan, size in (("rc", 17), ("net", 11), ("solo", 12), ("view", 2), ("dev", 1)):
                page.select_option("#plan", plan)
                self.assertEqual(page.locator(".record:not([hidden])").count(), size)
            for name in ("build", "config", "owner"):
                page.fill("#" + name, "fixture-" + name)
            status = page.locator("#DEV-01 select[data-field=status]")
            status.select_option("Pass")
            self.assertEqual(page.inner_text("#verdict"), "Incomplete")
            self.assertTrue(page.is_disabled("#plan"))
            self.assertFalse(page.is_editable("#build"))
            self.assertFalse(page.is_editable("#config"))
            page.fill("#DEV-01 [data-field=note]", "walk, ride, jump · logs-1")
            self.assertEqual(page.inner_text("#verdict"), "Ready for review")
            status.select_option("Blocked")
            self.assertEqual(page.inner_text("#verdict"), "Hold")
            status.select_option("Fail")
            page.select_option("#DEV-01 [data-field=severity]", "Major")
            page.select_option("#DEV-01 [data-field=priority]", "P1")
            page.fill("#DEV-01 [data-field=ticket]", "TEST-123 · 2/5")
            page.fill("#feedback", "Trial feedback")
            page.reload()
            self.assertEqual(page.inner_text("#verdict"), "Hold")
            with page.expect_download() as download:
                page.click("#export")
            report = download.value.path().read_text(encoding="utf-8")
            for item in ("fixture-build", "TEST-123 · 2/5", "Major", "P1", "Trial feedback",
                         "Hold", "Outside plan: FQA-01", "logs-1"):
                self.assertIn(item, report)
            self.assertNotIn("## FQA-01", report)
            page.once("dialog", lambda dialog: dialog.accept())
            page.click("#reset")
            self.assertEqual(page.input_value("#build"), "")
            self.assertEqual(status.input_value(), "Untested")
            self.assertTrue(page.is_enabled("#plan"))
            for width in (320, 375, 768, 1440):
                page.set_viewport_size({"width": width, "height": 800})
                self.assertLessEqual(page.evaluate("document.documentElement.scrollWidth"), width)
            page.add_init_script("Object.defineProperty(window, 'sessionStorage', {value: null})")
            page.reload()
            self.assertIn("storage unavailable", page.inner_text("#storage"))
            page.select_option("#plan", "rc")
            self.assertTrue(page.is_visible("#FQA-01 .record"))
            self.assertFalse(page.is_visible("#DEV-01 .record"))
            self.assertEqual(errors, [])
            browser.close()


if __name__ == "__main__":
    unittest.main()
