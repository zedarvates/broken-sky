import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace
from pathlib import Path
from PIL import Image
from audit import audit
import pipeline

from pipeline import SHOTS, compare, expected, inspect_run, record, verify, digest


class Pipeline(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.settings = dict(mode="Synthetic", size=[160, 90], map="Test")
        self.base = self.fixture("a")

    def fixture(self, name):
        folder = self.root / name
        (folder / SHOTS).mkdir(parents=True)
        lines = ["1 shot walk", "2 shot jump", "3 quit"]
        (folder / "scenario.txt").write_text("\n".join(lines))
        (folder / "engine.log").write_text("\n".join(
            "LogBrokenSky: Display: BSTest " + line.replace(" ", ".00: ", 1) for line in lines))
        for shot in ("walk", "jump"):
            im = Image.new("RGB", self.settings["size"])
            im.putpixel((10, 10), (200, 80, 10))
            if name == "b" and shot == "walk":
                im.putpixel((0, 0), (0, 0, 1))
            im.save(folder / SHOTS / (shot + ".png"))
        record(folder, 0, self.settings, name, "<test>", "mock")
        return folder

    def test_roundtrip(self):
        before = digest(self.base / "run.json")
        current = self.fixture("b")
        compare(self.base, current)
        audit(self.base, current)
        report = current / "report"
        self.assertIn("1 pixels", (report / "index.html").read_text("utf8"))
        self.assertIn("&lt;test&gt;", (report / "index.html").read_text("utf8"))
        self.assertTrue((report / "PROMPTS.md").exists())
        self.assertTrue((report / "walk/change.webp").exists())
        self.assertFalse((report / "jump/change.webp").exists())
        self.assertTrue((report / "jump/pair.png").exists())
        with self.assertRaises(FileExistsError):
            compare(self.base, current)
        self.assertEqual(digest(self.base / "run.json"), before)
        Image.new("RGB", (320, 120)).save(report / "walk/pair.png")
        with self.assertRaisesRegex(ValueError, "walk"):
            audit(self.base, current)

    def test_exit_and_log(self):
        with self.assertRaises(ValueError):
            inspect_run(self.base, 1, [160, 90])
        log = self.base / "engine.log"
        text = log.read_text()
        for bad in [text[:-1], text + "\nLogGame: Error: failure", text.replace("walk", "jump")]:
            log.write_text(bad)
            with self.assertRaises(ValueError):
                inspect_run(self.base, 0, [160, 90])

    def test_corrupt_missing_and_blank(self):
        shot = self.base / SHOTS / "jump.png"
        shot.write_bytes(b"bad")
        with self.assertRaises(OSError):
            verify(self.base)
        Image.new("RGB", (160, 90)).save(shot)
        with self.assertRaises(ValueError):
            verify(self.base)
        shot.unlink()
        with self.assertRaises(ValueError):
            verify(self.base)

    def test_modified_base(self):
        (self.base / SHOTS / "walk.png").write_bytes(
            (self.fixture("b") / SHOTS / "walk.png").read_bytes())
        with self.assertRaisesRegex(ValueError, "evidence"):
            verify(self.base)

    def test_invalid_scenario(self):
        path = self.root / "bad.txt"
        for text in ["1 shot ../x", "1 shot x\n2 shot X", "#! -Person\n1 shot x", "1 jump"]:
            path.write_text(text + "\n3 quit")
            with self.assertRaises(ValueError):
                expected(path)

    def test_incompatible(self):
        self.settings["size"] = [161, 90]
        with self.assertRaises(ValueError):
            compare(self.base, self.fixture("b"))

    def test_isolated_launch(self):
        project = self.root / "game"
        script = project / "Tools/Tests/example.txt"
        dll = project / "Binaries/Win64/UnrealEditor-BrokenSky.dll"
        version = self.root / "Engine/Build/Build.version"
        for path in (script, dll, version):
            path.parent.mkdir(parents=True)
        script.write_bytes((self.base / "scenario.txt").read_bytes())
        version.write_text('{"Changelist":1}')
        dll.write_bytes(b"fixture")
        slots = set()

        def fake_engine(cmd, **kwargs):
            options = dict(x.split("=", 1) for x in cmd if "=" in x)
            slots.add(options["-BSSaveSlot"])
            log = Path(options["-abslog"])
            self.assertEqual(Path(options["-UserDir"]), log.parent / "user")
            log.write_bytes((self.base / "engine.log").read_bytes())
            for name in ("walk.png", "jump.png"):
                (log.parent / SHOTS / name).write_bytes((self.base / SHOTS / name).read_bytes())
            return SimpleNamespace(returncode=0)

        args = SimpleNamespace(test="Tools/Tests/example.txt", width=160, height=90,
                               note="mock", map="/Game/Test", revision="mock",
                               out=self.root / "first", base=None)
        with patch.object(pipeline, "GAME", project), patch.dict(
                pipeline.os.environ, BROKEN_SKY_ENGINE=str(self.root)), patch.object(
                pipeline.subprocess, "run", side_effect=fake_engine) as runner:
            pipeline.launch(args)
            with self.assertRaises(FileExistsError):
                pipeline.launch(args)
            args.base, args.out = args.out, self.root / "next"
            pipeline.launch(args)
            self.assertEqual(runner.call_count, 2)
            self.assertEqual(len(slots), 2)
            audit(args.base, args.out)

