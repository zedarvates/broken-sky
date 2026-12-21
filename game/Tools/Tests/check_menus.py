"""Source and geometry checks for launch links, reader and Escape guide."""
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[3]
UI = ROOT / "game/Source/BrokenSky/UI"
title = (UI / "SBSHudTitle.cpp").read_text(encoding="utf-8")
menus = (UI / "SBSHudMenus.cpp").read_text(encoding="utf-8")
account = (UI / "BSAccountTitle.cpp").read_text(encoding="utf-8")


class MenuChecks(unittest.TestCase):
    def test_links(self):
        self.assertIn("I != LinkIntro", title)
        self.assertIn("I != LinkTerms || A.Page == EBSAccountPage::Login", title)
        self.assertIn("if (!LinkEnabled(I, A)) return Focused", title)
        self.assertIn("Links[I], Pointer, LinkEnabled(I, Model.Account)", title)
        for width, height in [(1600, 900), (1920, 1080), (2560, 1080), (1600, 1200)]:
            left = width - min(270, max(190, width * .19)) - 36
            self.assertGreater(left, width / 2 + 210)
            self.assertGreater(height - 340, 0)
            self.assertLess(height - 340 + 4 * 48 + 40, height - 72)

    def test_guide_routes_and_disabled_rows(self):
        entries = menus.split("GuideEntries[] = {")[1].split("};")[0]
        self.assertEqual(re.findall(r'TEXT\("(\w+)"\)', entries),
                         ["character", "bag", "skills", "log", "map", "settings"])
        self.assertEqual(entries.count("nullptr"), 8)
        self.assertIn("if (!GuideEntries[I].Window ||", menus)
        self.assertIn("GuideEntries[I].Window != nullptr", menus)
        self.assertLess(68 + 6 * 46 + 16 + 39, 411)
        self.assertLess(78 + 54 * 5 + 14 + 44, 498 - 50)

    def test_language_only_in_general(self):
        self.assertNotIn("LoginLanguageRect", title)
        self.assertNotIn("MenuLanguage", menus)
        self.assertNotIn("NextLanguage()", title + menus)
        self.assertEqual(menus.count("SettingsLanguageRect(Window)"), 2)
        self.assertEqual(menus.count("LanguageChoiceRect(Window, I)"), 2)
        self.assertIn("FBSText::SetLanguage(Cultures[I])", menus)
        self.assertIn("Model.SettingsTab == TabGeneral", menus)
        self.assertLess(62 + 36, 108)
        self.assertLess(130 + 5 * 68 + 54, 640 - 68)

    def test_explicit_consent(self):
        self.assertIn("else if (!bCheckedLaunchTerms)", account)
        self.assertIn("A.PendingTerms = A.TermsRevision", account)
        self.assertIn("Call == Op::Login && !A.PendingTerms.IsEmpty()", account)
        self.assertIn("A.TermsRevision = MoveTemp(A.PendingTerms)", account)
        self.assertIn('Route = TEXT("/terms/accept")', account)
        self.assertIn('Route = TEXT("/terms")', account)
        self.assertIn("Call != Op::Terms && Call != Op::Accept", account)
        self.assertIn("A.bTermsRequired && !A.TermsRevision.IsEmpty() && Net->IsLoggedIn()", account)
        self.assertIn("Model.Account.bReadingTerms && !Model.Account.bBusy && TitleInBox(Layout.Button(2), Local)", title)
        self.assertIn("Model.Account.bTermsRequired && ReaderPage + 1 == ReaderPages) Subsystem->AccountAction(EBSAccountAction::Accept)", title)
        self.assertIn('Answer.Text(TEXT("revision")) != A.TermsRevision', account)
        self.assertIn('TEXT("terms_required")', (UI.parent / "Net/BSNetCall.cpp").read_text(encoding="utf-8"))
        self.assertNotIn("EBSAccountAction::Accept", title.split("::OnKeyDown(")[1].split("::Tick(")[0])

    def test_public_news(self):
        net = (UI.parent / "Net/BSNetAccount.cpp").read_text(encoding="utf-8")
        request = net.split("void UBSNetAccount::ReadNews(")[1].split("\n}")[0]
        self.assertIn('TEXT("/news")', request)
        self.assertIn('TEXT("language")', request)
        self.assertNotIn("Session", request)
        self.assertIn("Layer->NewsRequest != Request", title)
        self.assertIn("NewsByLanguage.Find(FBSText::GetLanguage())", title)
        self.assertIn("TitleNews().Read(Paragraphs)", title)
        bulletin = json.loads((ROOT / "server/accounts/accounts/news.json").read_text(encoding="utf-8"))
        cultures = {path.parent.name for path in (ROOT / "game/Loc").glob("*/code_launch.json")}
        self.assertEqual(set(bulletin["texts"]), cultures | {"en"})

    def test_inventory_and_translations(self):
        inventory = (ROOT / "docs/MENU_INVENTORY.md").read_text(encoding="utf-8")
        self.assertIn("BS_TERMS_FILE", inventory)
        self.assertIn("/uo/login", inventory)
        self.assertIn("Watch intro", inventory)
        catalogs = list((ROOT / "game/Loc").glob("*/code_launch.json"))
        self.assertEqual(len(catalogs), 10)
        english = set(json.loads(catalogs[0].read_text(encoding="utf-8")))
        for file in catalogs:
            labels = json.loads(file.read_text(encoding="utf-8"))
            self.assertEqual(set(labels), english)
            self.assertTrue(all(labels.values()))
            self.assertTrue(all(f'BSLOC("{key}")' in title + menus for key in labels))


if __name__ == "__main__":
    unittest.main()
