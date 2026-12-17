import tempfile
import unittest
from pathlib import Path
from PIL import Image
from review import build


class ReviewTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.a, self.b = [self.root / name for name in ("a.png", "b.png")]
        Image.new("RGB", (240, 100), "red").save(self.a)
        Image.new("RGB", (240, 100), "blue").save(self.b)
        self.out = self.root / "out"

    def run_pair(self):
        build(self.a, self.b, self.out, ["old", "new"], "scene", "<script>")

    def test_animation(self):
        self.run_pair()
        with Image.open(self.out / "change.webp") as im:
            self.assertEqual(im.n_frames, 2)
            self.assertEqual(im.convert("RGB").getpixel((1, 40)), (255, 0, 0))
            im.seek(1)
            self.assertEqual(im.convert("RGB").getpixel((1, 40)), (0, 0, 255))
        self.assertIn("&lt;script&gt;", (self.out / "index.html").read_text("utf8"))

    def test_immutable(self):
        self.run_pair()
        with self.assertRaises(FileExistsError):
            self.run_pair()

    def test_identical(self):
        self.b = self.a
        self.run_pair()
        self.assertFalse((self.out / "change.webp").exists())

    def test_dimensions(self):
        Image.new("RGB", (120, 100)).save(self.b)
        with self.assertRaises(ValueError):
            self.run_pair()
        self.assertFalse(self.out.exists())

    def test_example(self):
        if not Path("demo/change.webp").exists():
            self.skipTest("Optional historical demo")
        with Image.open("demo/change.webp") as im:
            self.assertEqual(im.n_frames, 2)
            for i, name in enumerate(("base", "candidate")):
                im.seek(i)
                with Image.open(f"demo/{name}.png") as original:
                    self.assertEqual(im.convert("RGB").crop((0, 30, 480, 300)).tobytes(), original.tobytes())
