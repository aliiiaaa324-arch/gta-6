#!/usr/bin/env python3
"""Tests of tools/ios/verify_binary.py on hand-built Mach-O images (header, load commands, symbol table; no code).

  python3 -I tools/ios/test_verify_binary.py

Each test builds an image that is right except for one thing and checks that exactly that thing is reported.
"""
import os
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import verify_binary as vb  # noqa: E402


def _pad(b, align=8):
    return b + b"\0" * (-len(b) % align)


def build(cputype=vb.CPU_TYPE_ARM64, filetype=vb.MH_EXECUTE, flags=vb.MH_TWOLEVEL, platform=vb.PLATFORM_IOS,
          minos=(18, 0, 0), legacy_min=False, dylibs=("/usr/lib/libSystem.B.dylib",), undefined=(), defined=(), magic=vb.MH_MAGIC_64):
    """undefined: [(name, ordinal)], defined: [name]. Returns the bytes of a thin image."""
    cmds = []
    if platform is not None:
        v = (minos[0] << 16) | (minos[1] << 8) | minos[2]
        if legacy_min:
            cmds.append(struct.pack("<III", vb.LC_VERSION_MIN_IPHONEOS, 16, v) + struct.pack("<I", v))
        else:
            cmds.append(struct.pack("<IIIIII", vb.LC_BUILD_VERSION, 24, platform, v, v, 0))
    for d in dylibs:
        name = _pad(d.encode() + b"\0")
        cmds.append(struct.pack("<IIIIII", vb.LC_LOAD_DYLIB, 24 + len(name), 24, 0, 0, 0) + name)
    strtab = b"\0"
    syms = []
    for name, ordinal in undefined:
        syms.append((len(strtab), vb.N_EXT, 0, ordinal << 8))
        strtab += name.encode() + b"\0"
    for name in defined:
        syms.append((len(strtab), 0x0F, 1, 0))
        strtab += name.encode() + b"\0"
    # one STAB entry and one local symbol, which the verifier must ignore
    syms.append((len(strtab), 0x24, 0, 0))
    strtab += b"_stab\0"
    syms.append((len(strtab), 0x0E, 1, 0))
    strtab += b"_local\0"
    strtab = _pad(strtab)
    sizeofcmds = sum(len(c) for c in cmds) + 24
    symoff = 32 + sizeofcmds
    stroff = symoff + 16 * len(syms)
    cmds.append(struct.pack("<IIIIII", vb.LC_SYMTAB, 24, symoff, len(syms), stroff, len(strtab)))
    body = b"".join(cmds)
    head = struct.pack("<8I", magic, cputype, 0, filetype, len(cmds), len(body), flags, 0)
    table = b"".join(struct.pack("<IBBHQ", s, t, sec, d, 0) for s, t, sec, d in syms)
    return head + body + table + strtab


def run(blob, **kw):
    img = vb.parse(blob)
    res, imports = vb.check(img, **kw)
    return [t for ok, t in res if not ok], imports


GOOD = dict(
    dylibs=("/usr/lib/libSystem.B.dylib", "/System/Library/Frameworks/UIKit.framework/UIKit"),
    undefined=[("_malloc", 1), ("_OBJC_CLASS_$_UIView", 2)],
    defined=["_main", "_gta6rt_host_ios_main", "__ZN7FEXCore7Context6CreateEv"],
)


class VerifyBinary(unittest.TestCase):
    def test_good_image_has_no_failures(self):
        failed, imports = run(build(**GOOD), require_defined=["_gta6rt_host_ios_main"], require_defined_contains=["FEXCore"])
        self.assertEqual(failed, [])
        self.assertEqual(imports, {"libSystem.B.dylib": 1, "UIKit": 1})

    def test_stab_and_local_symbols_are_ignored(self):
        img = vb.parse(build(**GOOD))
        self.assertNotIn("_stab", img.defined)
        self.assertNotIn("_local", img.defined)

    def test_macos_platform_is_rejected(self):
        failed, _ = run(build(platform=1, **GOOD))
        self.assertEqual(len(failed), 1)
        self.assertIn("build platform", failed[0])

    def test_missing_build_version_is_rejected(self):
        failed, _ = run(build(platform=None, **GOOD))
        self.assertTrue(any("LC_BUILD_VERSION" in f for f in failed))

    def test_legacy_min_iphoneos_command_counts_as_ios(self):
        failed, _ = run(build(legacy_min=True, **GOOD))
        self.assertEqual(failed, [])

    def test_simulator_platform(self):
        self.assertEqual(run(build(platform=vb.PLATFORM_IOSSIMULATOR, **GOOD), simulator=True)[0], [])
        self.assertEqual(len(run(build(platform=vb.PLATFORM_IOS, **GOOD), simulator=True)[0]), 1)
        self.assertEqual(len(run(build(platform=vb.PLATFORM_IOSSIMULATOR, **GOOD))[0]), 1)

    def test_minimum_os_newer_than_allowed(self):
        failed, _ = run(build(minos=(26, 4, 0), **GOOD))
        self.assertEqual(len(failed), 1)
        self.assertIn("26.4", failed[0])
        self.assertEqual(run(build(minos=(26, 4, 0), **GOOD), max_minos=(26, 4))[0], [])

    def test_not_arm64(self):
        failed, _ = run(build(cputype=0x01000007, **GOOD))  # x86_64
        self.assertEqual(len(failed), 1)
        self.assertIn("arm64", failed[0])

    def test_not_an_executable(self):
        failed, _ = run(build(filetype=1, **GOOD))
        self.assertEqual(len(failed), 1)
        self.assertIn("MH_EXECUTE", failed[0])

    def test_flat_namespace(self):
        failed, _ = run(build(flags=0, **GOOD))
        self.assertEqual(len(failed), 1)
        self.assertIn("flat namespace", failed[0])

    def test_macos_only_frameworks_are_rejected(self):
        for fw in ("AppKit", "Cocoa", "Carbon", "IOKit", "AudioUnit"):
            dylibs = GOOD["dylibs"] + ("/System/Library/Frameworks/%s.framework/%s" % (fw, fw),)
            failed, _ = run(build(dylibs=dylibs, undefined=[], defined=GOOD["defined"]))
            self.assertEqual(len(failed), 1, fw)
            self.assertIn(fw, failed[0])

    def test_rosetta_runtime_is_rejected(self):
        for lib in ("/usr/lib/libRosetta.dylib", "/usr/lib/liboah.dylib", "/usr/lib/liboah.1.dylib"):
            failed, _ = run(build(dylibs=GOOD["dylibs"] + (lib,), undefined=[], defined=GOOD["defined"]))
            self.assertEqual(len(failed), 1, lib)

    def test_similar_names_are_not_rejected(self):
        dylibs = GOOD["dylibs"] + ("/usr/lib/libc++.1.dylib", "/System/Library/Frameworks/AudioToolbox.framework/AudioToolbox",
                                   "/System/Library/Frameworks/AppKitLike.framework/AppKitLike")
        self.assertEqual(run(build(dylibs=dylibs, undefined=[], defined=GOOD["defined"]))[0], [])

    def test_unresolved_symbols(self):
        for ordinal in (vb.SELF_LIBRARY_ORDINAL, vb.DYNAMIC_LOOKUP_ORDINAL, vb.EXECUTABLE_ORDINAL, 9):
            failed, _ = run(build(dylibs=GOOD["dylibs"], undefined=[("_nowhere", ordinal)], defined=GOOD["defined"]))
            self.assertEqual(len(failed), 1, ordinal)
            self.assertIn("_nowhere", failed[0])

    def test_allowed_unresolved_symbol(self):
        blob = build(dylibs=GOOD["dylibs"], undefined=[("_gta6rt_host_ios_main", vb.DYNAMIC_LOOKUP_ORDINAL)], defined=["_main"])
        self.assertEqual(len(run(blob)[0]), 1)
        self.assertEqual(run(blob, allow_undefined=["_gta6rt_host_ios_main"])[0], [])

    def test_weak_functions_of_a_header(self):
        header = """// gta6rt_not_this(void) weak_import
int gta6rt_a(const char* dir) __attribute__((weak_import));
void gta6rt_b2(float x,  // left (right)
               float y) __attribute__((weak_import));
int gta6rt_strong(int);
"""
        self.assertEqual(vb.weak_functions(header), ["_gta6rt_a", "_gta6rt_b2"])
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "ios", "App", "EngineBridge.h"), encoding="utf-8") as f:
            text = f.read()
        self.assertEqual(len(vb.weak_functions(text)), text.count("weak_import))"))
        self.assertIn("_gta6rt_host_ios_main", vb.weak_functions(text))

    def test_required_symbols(self):
        blob = build(dylibs=GOOD["dylibs"], undefined=[], defined=["_main"])
        failed, _ = run(blob, require_defined=["_gta6rt_host_ios_main"], require_defined_contains=["FEXCore"])
        self.assertEqual(len(failed), 2)

    def test_parse_errors(self):
        for blob, text in ((b"", "too short"), (b"\xca\xfe\xba\xbe" + b"\0" * 60, "fat"), (b"\x7fELF" + b"\0" * 60, "magic")):
            with self.assertRaises(vb.MachOError) as cm:
                vb.parse(blob)
            self.assertIn(text, str(cm.exception))
        good = build(**GOOD)
        with self.assertRaises(vb.MachOError):
            vb.parse(good[:40])  # load commands cut off
        bad = bytearray(good)
        struct.pack_into("<I", bad, 36, 4)  # first command: cmdsize 4 < 8
        with self.assertRaises(vb.MachOError):
            vb.parse(bytes(bad))

    def test_command_line_and_summary(self):
        with tempfile.TemporaryDirectory() as d:
            good, bad = os.path.join(d, "good"), os.path.join(d, "bad")
            summary = os.path.join(d, "summary.md")
            with open(good, "wb") as f:
                f.write(build(**GOOD))
            with open(bad, "wb") as f:
                f.write(build(platform=1, **GOOD))
            self.assertEqual(vb.main([good, "--summary", summary, "--require-defined", "_gta6rt_host_ios_main"]), 0)
            self.assertEqual(vb.main([bad, "--summary", summary]), 1)
            self.assertEqual(vb.main([os.path.join(d, "missing")]), 1)
            text = open(summary).read()
            self.assertIn("good: OK", text)
            self.assertIn("bad: 1 problem(s)", text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
