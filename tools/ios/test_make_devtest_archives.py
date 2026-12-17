#!/usr/bin/env python3
"""Tests of tools/ios/make_devtest_archives.py: the archives embedded in the app decode to what the app compares them with."""
import importlib.util
import io
import os
import re
import sys
import unittest
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

spec = importlib.util.spec_from_file_location("make_devtest_archives", os.path.join(HERE, "make_devtest_archives.py"))
gen = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gen)

INC = os.path.join(ROOT, "ios", "App", "UI", "DevTestArchives.inc")


def parse_inc(text):
    arrays = {}
    for m in re.finditer(r"static const unsigned char (\w+)\[\] = \{(.*?)\};", text, re.S):
        arrays[m.group(1)] = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{2})", m.group(2)))
    return arrays


class DevTestArchives(unittest.TestCase):
    def test_zip_members(self):
        z = zipfile.ZipFile(io.BytesIO(gen.make_zip()))
        self.assertIsNone(z.testzip())
        self.assertEqual([i.filename for i in z.infolist()], ["pkg/notes.txt", "pkg/data.bin", "pkg/sub/zero.bin"])
        self.assertEqual([i.compress_type for i in z.infolist()], [zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED, zipfile.ZIP_STORED])
        notes = z.read("pkg/notes.txt")
        self.assertEqual(notes.count(b"\n"), 40)
        self.assertTrue(notes.startswith(b"developer test line 000: unpacked by the system's libarchive\n"))
        self.assertTrue(notes.endswith(b"developer test line 039: unpacked by the system's libarchive\n"))
        data = z.read("pkg/data.bin")
        self.assertEqual(len(data), 256)
        self.assertEqual((data[0], data[1], data[2], data[36], data[255]), (3, 10, 17, 255, (255 * 7 + 3) & 255))
        self.assertEqual(z.read("pkg/sub/zero.bin"), b"")

    def test_rar5(self):
        rar = gen.read_rar5()
        self.assertEqual(rar[:8], b"Rar!\x1a\x07\x01\x00")
        self.assertEqual(len(rar), 109)
        self.assertIn(b"helloworld.txt", rar)
        self.assertIn(b"hello libarchive test suite!\n", rar)  # stored: the text is in the archive as it is

    def test_committed_file_is_current(self):
        with open(INC) as f:
            arrays = parse_inc(f.read())
        self.assertEqual(set(arrays), {"kDevTestZip", "kDevTestRar5"})
        self.assertEqual(arrays["kDevTestRar5"], gen.read_rar5())
        # A zlib of another version can deflate the same text to other bytes: compare what the ZIP holds, not its bytes.
        committed = zipfile.ZipFile(io.BytesIO(arrays["kDevTestZip"]))
        fresh = zipfile.ZipFile(io.BytesIO(gen.make_zip()))
        self.assertEqual([i.filename for i in committed.infolist()], [i.filename for i in fresh.infolist()])
        for name in committed.namelist():
            self.assertEqual(committed.read(name), fresh.read(name), name)
        self.assertEqual([i.compress_type for i in committed.infolist()], [i.compress_type for i in fresh.infolist()])

    def test_the_app_side_agrees(self):
        # DevTestCases.mm builds the expected contents again; these are the constants it must use.
        with open(os.path.join(ROOT, "ios", "App", "UI", "DevTestCases.mm")) as f:
            source = f.read()
        self.assertIn("developer test line %03d: unpacked by the system's libarchive\\n", source)
        self.assertIn("(i * 7 + 3) & 255", source)
        self.assertIn("hello libarchive test suite!\\n", source)


if __name__ == "__main__":
    unittest.main(verbosity=1)
