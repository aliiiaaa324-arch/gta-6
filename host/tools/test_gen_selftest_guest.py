#!/usr/bin/env python3
"""Tests of the engine self-test's guest blob: the committed .inc is current, the generator refuses what would break on the
device, every function of the blob is used by a case and named for the crash marker, and (Linux x86-64 only) the cases pass
natively. Run: python3 -I -B host/tools/test_gen_selftest_guest.py"""
import contextlib
import importlib.util
import io
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "src")


def load_generator():
    spec = importlib.util.spec_from_file_location("gen_selftest_guest", os.path.join(HERE, "gen_selftest_guest.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def have(*tools):
    return all(shutil.which(t) for t in tools)


def read(path):
    with open(path) as f:
        return f.read()


ON_LINUX_X86 = platform.system() == "Linux" and platform.machine() in ("x86_64", "AMD64")


@unittest.skipUnless(ON_LINUX_X86 and have("as", "objcopy", "readelf", "nm"), "needs GNU binutils for x86-64 (Linux)")
class GeneratorTests(unittest.TestCase):
    def setUp(self):
        self.gen = load_generator()

    def run_main(self, argv):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            rc = self.gen.main(argv)
        return rc, out.getvalue()

    def test_committed_include_matches_the_assembly(self):
        rc, out = self.run_main(["--check"])
        self.assertEqual(rc, 0, out)

    def assemble_text(self, text):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "g.S")
            with open(path, "w") as f:
                f.write(text)
            return self.gen.assemble(path)

    @unittest.skipUnless(have("clang") or have("clang-18"), "needs clang's integrated assembler to cross-check GNU as")
    def test_llvm_assembler_makes_the_same_bytes(self):
        # The .inc must not depend on which assembler (or binutils release) produced it.
        clang = shutil.which("clang") or shutil.which("clang-18")
        code, _ = self.gen.assemble(self.gen.SRC)
        with tempfile.TemporaryDirectory() as tmp:
            obj, raw = os.path.join(tmp, "l.o"), os.path.join(tmp, "l.bin")
            cc = subprocess.run([clang, "-c", "-target", "x86_64-linux-gnu", "-x", "assembler", "-o", obj, self.gen.SRC],
                                capture_output=True, text=True)
            if cc.returncode != 0 and "unknown target" in cc.stderr + cc.stdout:
                self.skipTest("this clang has no x86 backend")
            self.assertEqual(cc.returncode, 0, cc.stderr)
            subprocess.run(["objcopy", "-O", "binary", "-j", ".text", obj, raw], check=True)
            with open(raw, "rb") as f:
                self.assertEqual(f.read(), code)

    def test_plain_function_is_accepted(self):
        code, syms = self.assemble_text(".intel_syntax noprefix\n.text\n.globl f\nf:\n mov rax, rcx\n ret\n")
        self.assertEqual(syms, {"f": 0})
        self.assertEqual(code, bytes([0x48, 0x89, 0xC8, 0xC3]))

    def test_call_to_a_global_symbol_is_refused(self):
        # `call g` would be left as a relocation (the displacement stays 0), so the copy on the phone would call the next instruction.
        with self.assertRaises(SystemExit) as e:
            self.assemble_text(".intel_syntax noprefix\n.text\n.globl g\ng:\n call g\n ret\n")
        self.assertIn("relocations", str(e.exception))

    def test_local_label_call_is_resolved(self):
        code, _ = self.assemble_text(".intel_syntax noprefix\n.text\n.globl g\ng:\n.Lg:\n call .Lg\n ret\n")
        self.assertEqual(code[:5], bytes([0xE8, 0xFB, 0xFF, 0xFF, 0xFF]))  # call -5: back to itself

    def test_data_sections_are_refused(self):
        with self.assertRaises(SystemExit) as e:
            self.assemble_text(".intel_syntax noprefix\n.text\n.globl f\nf:\n ret\n.data\n.quad 1\n")
        self.assertIn("sections", str(e.exception))

    def test_stale_include_is_detected(self):
        real = self.gen.OUT
        with tempfile.TemporaryDirectory() as tmp:
            stale = os.path.join(tmp, "x.inc")
            with open(stale, "w") as f:
                f.write(read(real).replace("0x48", "0x49", 1))
            self.gen.OUT = stale
            try:
                rc, out = self.run_main(["--check"])
                self.assertEqual(rc, 1)
                self.assertIn("stale", out)
            finally:
                self.gen.OUT = real


class ConsistencyTests(unittest.TestCase):
    def test_alignment_padding_is_explicit(self):
        # Without a fill value GNU as pads code with multi-byte NOPs whose spelling changed between binutils releases; the
        # first CI run on a newer runner then saw a "stale" .inc although the code was the same. 0xcc (int3) is unreachable
        # padding and spelled the same by every assembler.
        for number, line in enumerate(read(os.path.join(HERE, "selftest_guest.S")).splitlines(), 1):
            code = line.split("//")[0].strip()
            if re.match(r"\.(p2align|balign|align)\b", code):
                self.assertRegex(code, r",\s*0x[0-9a-fA-F]+\s*$", "selftest_guest.S:%d: alignment without a fill byte" % number)

    def functions(self):
        return re.findall(r"kGuestOff_(\w+) = ", read(os.path.join(SRC, "ios_selftest_guest.inc")))

    def test_blob_has_functions(self):
        self.assertGreaterEqual(len(self.functions()), 10)

    def test_every_function_is_used_by_a_case(self):
        # The portable cases (also run natively) are in selftest_core.h; the exception handling cases only make sense under
        # seh/ and live in ios_selftest.cpp, beside the unwind data they need.
        cases = read(os.path.join(SRC, "selftest_core.h")) + read(os.path.join(SRC, "ios_selftest.cpp"))
        for name in self.functions():
            self.assertIn("kGuestOff_" + name, cases.replace('{kGuestOff_%s, "%s"}' % (name, name), ""),
                          name + " is in the blob but no case uses it")

    def test_every_function_has_a_name_for_the_crash_marker(self):
        ios = read(os.path.join(SRC, "ios_selftest.cpp"))
        for name in self.functions():
            self.assertIn('{kGuestOff_%s, "%s"}' % (name, name), ios, name + " is missing from kFnNames")

    def test_include_has_no_absolute_addresses_in_comments_or_code(self):
        text = read(os.path.join(SRC, "ios_selftest_guest.inc"))
        self.assertIn("source-sha256:", text)
        self.assertNotIn("/home/", text)


@unittest.skipUnless(ON_LINUX_X86 and have("g++"), "runs x86-64 code natively: Linux x86-64 with g++")
class NativeHarnessTests(unittest.TestCase):
    def test_cases_pass_on_real_hardware(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "selftest_native")
            cc = subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-Werror", "-I", SRC,
                                 os.path.join(HERE, "selftest_native_test.cpp"), "-o", exe], capture_output=True, text=True)
            self.assertEqual(cc.returncode, 0, cc.stderr)
            run = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("native x86-64 run: PASS", run.stdout)
            self.assertEqual(run.stdout.count("0 failed"), 2)  # both copies of the blob
            self.assertNotIn("FAIL", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
