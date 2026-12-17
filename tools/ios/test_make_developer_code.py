#!/usr/bin/env python3
"""Tests of make_developer_code.py and of the committed ios/App/UI/DevCode.inc: the file holds a hash and never the code."""
import hashlib
import os
import re
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_developer_code as tool  # noqa: E402

ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
COMMITTED = os.path.join(ROOT, "ios", "App", "UI", "DevCode.inc")


def parse_inc(text):
    rounds = int(re.search(r"kDevCodeRounds = (\d+);", text).group(1))

    def array(name):
        m = re.search(r"%s\[(\d+)\] = \{(.*?)\};" % name, text, re.S)
        data = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-f]{2})", m.group(2)))
        assert len(data) == int(m.group(1)), name
        return data

    return rounds, array("kDevCodeSalt"), array("kDevCodeHash")


class MakeDeveloperCode(unittest.TestCase):
    def test_a_code_is_compared_in_one_form(self):
        self.assertEqual(tool.normalise("k7qm-4vxd"), "K7QM4VXD")
        self.assertEqual(tool.normalise(" K7QM 4VXD \n"), "K7QM4VXD")
        self.assertEqual(tool.normalise("---"), "")

    def test_the_derivation_is_pbkdf2_hmac_sha256(self):
        # The vector the C++ test (ios/App/tests/dev_code_test.cpp) also checks.
        self.assertEqual(hashlib.pbkdf2_hmac("sha256", b"password", b"salt", 1, 32).hex(),
                         "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b")
        salt = bytes(range(16))
        self.assertEqual(tool.derive("k7qm-4vxd", salt, 3), hashlib.pbkdf2_hmac("sha256", b"K7QM4VXD", salt, 3, 32))

    def test_new_codes_are_random_and_easy_to_read_off_a_screen(self):
        codes = {tool.new_code() for _ in range(200)}
        self.assertGreater(len(codes), 195)
        for c in codes:
            self.assertRegex(c, r"^[A-Z2-9]{5}-[A-Z2-9]{5}$")
            self.assertFalse(set(c) & set("IO01"), c)

    def test_the_written_file_holds_the_hash_and_not_the_code(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "DevCode.inc")
            code = "ABCDE-FGHJK"
            salt = bytes(range(100, 116))
            text = tool.write_inc(out, code, salt=salt, rounds=1000)
            self.assertEqual(open(out, encoding="ascii").read(), text)
            rounds, got_salt, got_hash = parse_inc(text)
            self.assertEqual((rounds, got_salt), (1000, salt))
            self.assertEqual(got_hash, hashlib.pbkdf2_hmac("sha256", b"ABCDEFGHJK", salt, 1000, 32))
            for form in (code, code.replace("-", ""), code.lower(), code.replace("-", "").lower()):
                self.assertNotIn(form, text)
            self.assertNotIn(code.replace("-", "").encode().hex(), text.lower())

    def test_main_prints_the_code_once_and_refuses_a_short_one(self):
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "x.inc")
            self.assertEqual(tool.main(["make_developer_code.py", "--out", out, "--rounds", "10", "--code", "ABCDE-FGHJK"]), 0)
            self.assertTrue(os.path.exists(out))
            os.remove(out)
            self.assertEqual(tool.main(["make_developer_code.py", "--out", out, "--rounds", "10", "--code", "SHORT"]), 2)
            self.assertFalse(os.path.exists(out))

    def test_the_committed_file_is_a_real_hash(self):
        text = open(COMMITTED, encoding="ascii").read()
        rounds, salt, digest = parse_inc(text)
        self.assertGreaterEqual(rounds, 300000, "a guess has to cost real time")
        self.assertEqual((len(salt), len(digest)), (16, 32))
        self.assertNotEqual(salt, bytes(16))
        self.assertNotEqual(digest, bytes(32))
        self.assertEqual(text.count("static const"), 3)

    def test_the_app_side_uses_what_the_file_defines(self):
        mm = open(os.path.join(ROOT, "ios", "App", "UI", "DeveloperMode.mm"), encoding="utf-8").read()
        self.assertIn('#include "DevCode.inc"', mm)
        for name in ("kDevCodeRounds", "kDevCodeSalt", "kDevCodeHash"):
            self.assertIn(name, mm)
        self.assertIn("devcode::matches", mm)


if __name__ == "__main__":
    unittest.main()
