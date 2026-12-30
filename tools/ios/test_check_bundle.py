#!/usr/bin/env python3
"""Tests of check_bundle.py: fake app bundles built in a temp dir, and the real sources of the app."""
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_bundle as cb  # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, "..", ".."))


def chunk(kind, body):
    return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)


def png(w, h, colour_type=2, cgbi=False, trns=False):
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour_type]
    raw = b"".join(b"\x00" + bytes(w * channels) for _ in range(h))
    out = cb.PNG_MAGIC
    if cgbi:
        out += chunk(b"CgBI", b"\x50\x00\x20\x06")
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, colour_type, 0, 0, 0))
    if trns:
        out += chunk(b"tRNS", b"\x00")
    return out + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")


def plist(name=cb.APP_NAME, display=cb.APP_NAME, icons=("AppIcon60x60",), with_icons=True, executable="PortBeta",
          identifier="com.portbeta.app", minimum="18.0"):
    d = {"CFBundleName": name, "CFBundleDisplayName": display, "CFBundleExecutable": executable, "CFBundleIdentifier": identifier}
    if minimum is not None:
        d["MinimumOSVersion"] = minimum
    if with_icons:
        d["CFBundleIcons"] = {"CFBundlePrimaryIcon": {"CFBundleIconFiles": list(icons)}}
    return d


class Bundle:
    """A throw-away .app folder."""

    def __init__(self, test, info=None, fmt=plistlib.FMT_XML, files=None, executable_file="PortBeta"):
        self.dir = tempfile.TemporaryDirectory()
        test.addCleanup(self.dir.cleanup)
        self.path = os.path.join(self.dir.name, "PortBeta.app")
        os.makedirs(self.path)
        with open(os.path.join(self.path, "Info.plist"), "wb") as f:
            plistlib.dump(info if info is not None else plist(), f, fmt=fmt)
        files = {"AppIcon60x60@2x.png": png(120, 120), "AppIcon60x60@3x.png": png(180, 180)} if files is None else files
        for name, data in files.items():
            with open(os.path.join(self.path, name), "wb") as f:
                f.write(data)
        if executable_file:
            with open(os.path.join(self.path, executable_file), "wb") as f:
                f.write(b"\xcf\xfa\xed\xfe")

    def add_frame_test(self):
        shutil.copytree(os.path.join(REPO, "tools", "ios", "test_title", "package"), os.path.join(self.path, "FrameTest"))

    def run(self):
        return cb.check_plist(os.path.join(self.path, "Info.plist"), self.path, bundle_dir=self.path)


def failures(results):
    return [t for ok, t in results if not ok]


class BundleTests(unittest.TestCase):
    def test_good_bundle(self):
        res = Bundle(self).run()
        self.assertEqual(failures(res), [])
        self.assertTrue(any("AppIcon60x60@3x.png: 180x180, opaque" in t for _, t in res))

    def test_binary_plist_is_read(self):
        self.assertEqual(failures(Bundle(self, fmt=plistlib.FMT_BINARY).run()), [])

    def test_program_of_the_frame_test(self):
        b = Bundle(self)
        self.assertEqual(len(failures(cb.check_frame_test(b.path))), 3)
        b.add_frame_test()
        self.assertEqual(failures(cb.check_frame_test(b.path)), [])

    def test_minimum_os_version(self):
        # a Ninja build had none (the engine IPA of 5b5dc0a): the checker must say so
        f = failures(Bundle(self, info=plist(minimum=None)).run())
        self.assertEqual(len(f), 1)
        self.assertTrue("MinimumOSVersion" in f[0])
        self.assertEqual(len(failures(Bundle(self, info=plist(minimum="eighteen")).run())), 1)
        self.assertEqual(len(failures(Bundle(self, info=plist(minimum="26")).run())), 1)  # a bare major is not a version here
        self.assertEqual(failures(Bundle(self, info=plist(minimum="26.0")).run()), [])

    def test_wrong_name(self):
        f = failures(Bundle(self, info=plist(name="PORT BETA", display="PORT BETA")).run())
        self.assertEqual(len(f), 2)
        self.assertIn("CFBundleDisplayName", " ".join(f))

    def test_display_name_only_wrong(self):
        f = failures(Bundle(self, info=plist(display="Something")).run())
        self.assertEqual(len(f), 1)
        self.assertIn("'Something'", f[0])

    def test_no_icon_keys(self):
        f = failures(Bundle(self, info=plist(with_icons=False)).run())
        self.assertEqual(len(f), 1)
        self.assertIn("CFBundleIcons", f[0])

    def test_empty_icon_list(self):
        f = failures(Bundle(self, info=plist(icons=())).run())
        self.assertEqual(len(f), 1)

    def test_icon_names_edge_cases(self):
        self.assertIsNone(cb.icon_names({}))
        self.assertIsNone(cb.icon_names({"CFBundleIcons": []}))
        self.assertIsNone(cb.icon_names({"CFBundleIcons": {"CFBundlePrimaryIcon": {"CFBundleIconFiles": "AppIcon"}}}))
        self.assertIsNone(cb.icon_names({"CFBundleIcons": {"CFBundlePrimaryIcon": {"CFBundleIconFiles": [""]}}}))
        self.assertEqual(cb.icon_names(plist()), ["AppIcon60x60"])

    def test_missing_3x(self):
        f = failures(Bundle(self, files={"AppIcon60x60@2x.png": png(120, 120)}).run())
        self.assertEqual(f, ["AppIcon60x60@3x.png is missing"])

    def test_wrong_size(self):
        f = failures(Bundle(self, files={"AppIcon60x60@2x.png": png(100, 100), "AppIcon60x60@3x.png": png(180, 180)}).run())
        self.assertEqual(f, ["AppIcon60x60@2x.png is 100x100, expected 120x120"])

    def test_alpha_is_refused(self):
        f = failures(Bundle(self, files={"AppIcon60x60@2x.png": png(120, 120, 6), "AppIcon60x60@3x.png": png(180, 180)}).run())
        self.assertEqual(len(f), 1)
        self.assertIn("alpha", f[0])

    def test_grey_alpha_and_transparency_chunk_are_refused(self):
        for kw in ({"colour_type": 4}, {"colour_type": 3, "trns": True}):
            f = failures(Bundle(self, files={"AppIcon60x60@2x.png": png(120, 120, **kw), "AppIcon60x60@3x.png": png(180, 180)}).run())
            self.assertEqual(len(f), 1, kw)
            self.assertIn("alpha", f[0])

    def test_xcode_optimized_png_is_accepted_with_a_note(self):
        res = Bundle(self, files={"AppIcon60x60@2x.png": png(120, 120, 6, cgbi=True), "AppIcon60x60@3x.png": png(180, 180, 6, cgbi=True)}).run()
        self.assertEqual(failures(res), [])
        self.assertTrue(any("Xcode-optimized" in t for _, t in res))

    def test_not_a_png_and_truncated_png(self):
        f = failures(Bundle(self, files={"AppIcon60x60@2x.png": b"hello", "AppIcon60x60@3x.png": png(180, 180)[:20]}).run())
        self.assertEqual(len(f), 2)
        self.assertIn("not a PNG", f[0])
        self.assertIn("truncated", f[1])

    def test_unreadable_plist(self):
        b = Bundle(self)
        with open(os.path.join(b.path, "Info.plist"), "w") as f:
            f.write("this is not a plist")
        f = failures(b.run())
        self.assertEqual(len(f), 1)
        self.assertIn("cannot be read", f[0])

    def test_xcode_placeholders_left_by_a_ninja_build_are_refused(self):
        # What a CMake Ninja/Makefile build did with the old Info.plist: it copied "$(EXECUTABLE_NAME)" as it was, and the app could not be installed.
        b = Bundle(self, info=plist(executable="$(EXECUTABLE_NAME)", identifier="$(PRODUCT_BUNDLE_IDENTIFIER)"))
        f = failures(b.run())
        self.assertTrue(any("unexpanded placeholders" in t and "$(EXECUTABLE_NAME)" in t for t in f), f)
        self.assertTrue(any("is not a file of the bundle" in t for t in f), f)
        self.assertTrue(any("not a reverse-DNS identifier" in t for t in f), f)

    def test_placeholder_in_any_other_value_is_found(self):
        info = plist()
        info["UIRequiredDeviceCapabilities"] = ["arm64", "${CAPS}"]
        info["Nested"] = {"inner": "$(X)"}
        holes = cb.placeholders(info)
        self.assertEqual(len(holes), 2)
        self.assertIn("UIRequiredDeviceCapabilities[1]", " ".join(holes))
        self.assertIn("Nested/inner", " ".join(holes))
        self.assertEqual(cb.placeholders(plist()), [])

    def test_executable_must_exist_in_a_built_bundle(self):
        f = failures(Bundle(self, executable_file=None).run())
        self.assertEqual(f, ["CFBundleExecutable 'PortBeta' is not a file of the bundle"])

    def test_executable_that_is_a_folder_is_refused(self):
        b = Bundle(self, executable_file=None)
        os.makedirs(os.path.join(b.path, "PortBeta"))
        self.assertEqual(len(failures(b.run())), 1)

    def test_missing_executable_and_identifier_keys(self):
        info = plist()
        del info["CFBundleExecutable"]
        del info["CFBundleIdentifier"]
        f = failures(Bundle(self, info=info).run())
        self.assertEqual(f, ["CFBundleExecutable is missing", "CFBundleIdentifier is None, not a reverse-DNS identifier"])

    def test_identifier_shapes(self):
        for good in ("com.portbeta.app", "a.b", "com.example.My-App1"):
            self.assertEqual(failures(Bundle(self, info=plist(identifier=good)).run()), [], good)
        for bad in ("portbeta", "com..app", ".com.app", "com.app.", "com.port beta.app", "", "com/portbeta"):
            self.assertEqual(len(failures(Bundle(self, info=plist(identifier=bad)).run())), 1, bad)

    def test_two_icon_names_are_all_checked(self):
        b = Bundle(self, info=plist(icons=("AppIcon60x60", "Other")))
        self.assertEqual(failures(b.run()), ["Other@2x.png is missing", "Other@3x.png is missing"])


class CommandLineTests(unittest.TestCase):
    def cmd(self, *args):
        return subprocess.run([sys.executable, "-I", "-B", os.path.join(HERE, "check_bundle.py"), *args], capture_output=True, text=True)

    def test_exit_codes_and_summary(self):
        good, bad = Bundle(self), Bundle(self, info=plist(display="x"))
        good.add_frame_test()
        bad.add_frame_test()
        with tempfile.TemporaryDirectory() as d:
            summary = os.path.join(d, "summary.md")
            r = self.cmd(good.path, "--summary", summary)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            r = self.cmd(bad.path, "--summary", summary)
            self.assertEqual(r.returncode, 1)
            self.assertIn("FAIL: CFBundleDisplayName", r.stdout)
            with open(summary) as sf:
                text = sf.read()
            self.assertIn("PortBeta.app name and icon: OK", text)
            self.assertIn("name and icon: 1 problem(s)", text)
            self.assertIn("❌", text)

    def test_missing_bundle(self):
        r = self.cmd(os.path.join(tempfile.gettempdir(), "no-such-folder.app"))
        self.assertEqual(r.returncode, 1)
        self.assertIn("cannot be read", r.stdout)


class RealSourcesTests(unittest.TestCase):
    """The icon and name that the real app is built from. A bad replacement of the icon files fails here, before any build."""

    def test_sources_pass(self):
        res = cb.check_plist(os.path.join(REPO, "ios", "App", "Info.plist"), os.path.join(REPO, "ios", "App", "Resources"))
        self.assertEqual(failures(res), [])
        self.assertEqual(len(res), 9)  # two names, no placeholders, executable, identifier, minimum OS, the icon list, two icon sizes

    def test_source_mode_from_the_command_line(self):
        r = subprocess.run([sys.executable, "-I", "-B", os.path.join(HERE, "check_bundle.py"), "--source", os.path.join(REPO, "ios", "App")],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
