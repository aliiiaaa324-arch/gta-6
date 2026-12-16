#!/usr/bin/env python3
"""Tests of make_app_icons.py (needs Pillow; skipped where it is not installed). The CI host-tests job installs it in a venv."""
import contextlib
import io
import importlib.util
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
HAVE_PIL = importlib.util.find_spec("PIL") is not None
if HAVE_PIL:
    from PIL import Image

    sys.path.insert(0, HERE)
    import make_app_icons as mai  # noqa: E402
    import check_bundle as cb  # noqa: E402


@unittest.skipUnless(HAVE_PIL, "Pillow is not installed")
class MakeIconsTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.out = os.path.join(self.tmp.name, "out")

    def path(self, name):
        return os.path.join(self.tmp.name, name)

    def run_tool(self, *args):
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            code = mai.main(["make_app_icons.py", *args])
        return code, err.getvalue()

    def test_square_picture_gives_both_sizes_that_the_bundle_check_accepts(self):
        Image.new("RGB", (1024, 1024), (200, 30, 90)).save(self.path("in.png"))
        self.assertEqual(self.run_tool(self.path("in.png"), self.out)[0], 0)
        for name, px in mai.SIZES.items():
            ok, text = cb.check_icon_file(os.path.join(self.out, name), px)
            self.assertTrue(ok, text)

    def test_transparent_wide_picture_is_flattened_and_centred(self):
        wide = Image.new("RGBA", (600, 300), (0, 0, 0, 0))
        wide.paste((255, 80, 120, 255), (0, 100, 600, 200))
        wide.save(self.path("wide.png"))
        self.assertEqual(self.run_tool(self.path("wide.png"), self.out)[0], 0)
        big = Image.open(os.path.join(self.out, "AppIcon60x60@3x.png"))
        self.assertEqual((big.size, big.mode), ((180, 180), "RGB"))
        self.assertEqual(big.getpixel((2, 2)), mai.BACKGROUND)   # the transparent area became the app background
        self.assertEqual(big.getpixel((90, 90)), (255, 80, 120))  # the bar is in the middle
        self.assertEqual(big.getpixel((90, 8)), mai.BACKGROUND)  # and the padding above it is background

    def test_refusals(self):
        Image.new("RGB", (100, 100)).save(self.path("tiny.png"))
        with open(self.path("bad.png"), "w") as f:
            f.write("nope")
        for name, text in (("tiny.png", "too small"), ("bad.png", "cannot be read"), ("missing.png", "cannot be read")):
            code, err = self.run_tool(self.path(name), self.out)
            self.assertEqual(code, 1, name)
            self.assertIn(text, err)
        self.assertFalse(os.path.exists(self.out), "nothing is written when the picture is refused")

    def test_help(self):
        self.assertEqual(self.run_tool()[0], 2)


if __name__ == "__main__":
    unittest.main(verbosity=2)
