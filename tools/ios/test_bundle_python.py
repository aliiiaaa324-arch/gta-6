#!/usr/bin/env python3
"""Tests of bundle_python.py with a made-up package: python3 -I -B tools/ios/test_bundle_python.py"""
import os
import plistlib
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bundle_python  # noqa: E402


def put(path, data=b"x"):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data if isinstance(data, bytes) else plistlib.dumps(data))


class Bundle(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.app, package = os.path.join(self.tmp.name, "A.app"), os.path.join(self.tmp.name, "Python.xcframework")
        put(os.path.join(self.app, "Info.plist"), {"CFBundleIdentifier": "com.example.app"})
        for part, platform in (("ios-arm64", "iPhoneOS"), ("ios-arm64_x86_64-simulator", "iPhoneSimulator")):
            put(os.path.join(package, part, "Python.framework", "Python"), platform.encode())
            put(os.path.join(package, part, "Python.framework", "Headers", "Python.h"))
            put(os.path.join(package, part, "Python.framework", "Info.plist"),
                {"MinimumOSVersion": "13.0", "CFBundleSupportedPlatforms": [platform]})
            for name in ("math", "_struct", "_ssl", "_testcapi", "_codecs_jp"):
                put(os.path.join(package, part, "lib-arm64", "python3.99", "lib-dynload", name + ".cpython-399-x.so"), name.encode())
        for name in ("os.py", "LICENSE.txt", "json/__init__.py", "json/__pycache__/a.pyc", "test/test_os.py", "tkinter/__init__.py"):
            put(os.path.join(package, "lib", "python3.99", *name.split("/")))
        self.package = package

    def tearDown(self):
        self.tmp.cleanup()

    def files(self):
        return {os.path.relpath(os.path.join(d, n), self.app).replace(os.sep, "/") for d, _, names in os.walk(self.app) for n in names}

    def read(self, name):
        with open(os.path.join(self.app, *name.split("/")), "rb") as f:
            return f.read()

    def test_what_is_copied(self):
        for simulator, platform in ((True, "iPhoneSimulator"), (False, "iPhoneOS")):  # the second finds the first's files
            modules, ours = bundle_python.bundle(self.app, self.package, simulator)
            files = self.files()
            self.assertEqual(modules, 2)
            self.assertEqual({f for f in files if f.startswith("Frameworks/")},
                             {"Frameworks/Python.framework/Python", "Frameworks/Python.framework/Info.plist"}
                             | {"Frameworks/%s.framework/%s" % (m, n) for m in ("math", "_struct") for n in (m, m + ".origin", "Info.plist")})
            self.assertEqual({f for f in files if f.startswith("python/lib/")},
                             {"python/lib/python3.99/" + n for n in ("os.py", "LICENSE.txt", "json/__init__.py",
                                                                      "lib-dynload/math.cpython-399-x.fwork", "lib-dynload/_struct.cpython-399-x.fwork")})
            self.assertEqual(self.read("Frameworks/Python.framework/Python"), platform.encode())
            self.assertIn("Licenses/Python-LICENSE.txt", files)
            self.assertIn("Licenses/SPIRV-Cross-LICENSE.txt", files)
            self.assertEqual(len([f for f in files if f.startswith("python/tools/") and f.endswith(".py")]), ours)

    def test_modules_find_each_other(self):
        bundle_python.bundle(self.app, self.package, False)
        identifiers = set()
        for name in ("math", "_struct"):
            place = "python/lib/python3.99/lib-dynload/%s.cpython-399-x.fwork" % name
            library = self.read(place).decode().strip()
            self.assertEqual(self.read(library), name.encode())
            self.assertEqual(self.read(library + ".origin").decode().strip(), place)
            info = plistlib.loads(self.read(library.rpartition("/")[0] + "/Info.plist"))
            self.assertEqual(info["CFBundleExecutable"], name)
            self.assertRegex(info["CFBundleIdentifier"], r"^com\.example\.app\.python\.[a-z0-9-]+$")
            self.assertEqual((info["MinimumOSVersion"], info["CFBundleSupportedPlatforms"]), ("13.0", ["iPhoneOS"]))
            identifiers.add(info["CFBundleIdentifier"])
        self.assertEqual(len(identifiers), 2)

    def test_scripts(self):
        names = [os.path.basename(p)[:-3] for p in bundle_python.scripts()]
        self.assertEqual(len(names), len(set(names)))
        for name in ("maker", "rdna2spirv", "spirv_asm", "shaderc_msl", "mesh_split", "textures", "ttpf_mips", "mesh_tg_pack"):  # the last: from inside a function
            self.assertIn(name, names)


if __name__ == "__main__":
    unittest.main()
