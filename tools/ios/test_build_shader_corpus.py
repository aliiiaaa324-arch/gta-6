#!/usr/bin/env python3
"""Tests for tools/ios/build_shader_corpus.py on synthetic folders (no game data, no translator run).

What they prove: the vertex-shader list, the link tree (the package is never written), the command lines handed to the
repository's tools, the refusals, and - with the repository's real assemble_corpus.py and strip_float_controls.py - that the
steps names -> assemble -> verify hang together on a tiny corpus. What they do not prove: that make_game.py or the
translator produce good modules; that needs the real package.

  python3 -I -B tools/ios/test_build_shader_corpus.py
"""
import contextlib
import io
import json
import os
import stat
import struct
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_shader_corpus as bsc  # noqa: E402


def spv(*, denorm=False):
    """A tiny SPIR-V module: header, capabilities, an execution mode, then OpFunction (where strip() stops)."""
    words = [0x07230203, 0x00010500, 0, 12, 0]
    words += [(2 << 16) | 17, 1]                       # OpCapability Shader
    if denorm:
        words += [(2 << 16) | 17, 4464]                # OpCapability DenormPreserve
        words += [(4 << 16) | 16, 5, 4459, 16]         # OpExecutionMode %5 DenormPreserve 16
    words += [(5 << 16) | 54, 2, 6, 0, 3]              # OpFunction
    return struct.pack("<%dI" % len(words), *words)


def meta(stage, denorm=False):
    m = {"stage": stage, "capabilities": ["Shader"] + (["DenormPreserve"] if denorm else [])}
    if denorm:
        m["float_controls"] = ["shaderDenormPreserveFloat16"]
    return m


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb" if isinstance(data, bytes) else "w") as f:
        f.write(data)


def rd(path, mode="rb"):
    with open(path, mode) as f:
        return f.read()


def dump(path, obj):
    write(path, json.dumps(obj))


def make_base(work):
    """make_game's corpus in miniature: main (1 vs, 2 ps) and the exe sub-part (1 vs, 1 ps); the other parts empty."""
    base = os.path.join(work, "shaders", "spirv")
    main = {"vsA": meta("vs", True), "psB": meta("ps", True), "csC": meta("cs")}
    exe = {"container_00": meta("vs", True), "container_06": meta("ps", True)}
    dump(os.path.join(base, "index.json"), main)
    dump(os.path.join(base, "exe", "index.json"), exe)
    for part in ("fspx", "bvh", "library"):
        dump(os.path.join(base, part, "index.json"), {})
    for n in main:
        write(os.path.join(base, n + ".spv"), spv(denorm=main[n]["capabilities"] != ["Shader"]))
    for n in exe:
        write(os.path.join(base, "exe", n + ".spv"), spv(denorm=True))
    write(os.path.join(base, "native_hashes.txt"), "0123 vs ../dxbc/x.dxbc\n")
    write(os.path.join(base, "wave64_emulate.txt"), "csC\n")
    write(os.path.join(work, "shaders", "dxbc", "x.dxbc"), b"DXBC-x")
    write(os.path.join(work, "shaders", "dxbc", "y.dxbc"), b"DXBC-y")
    write(os.path.join(work, "shaders", "dxbc", "notes.txt"), "not a container")
    return base


def make_retranslation(out):
    """What build_corpus.py --names writes for the vertex shaders (its manifest lists them; each part has an index)."""
    r = os.path.join(out, "retrans")
    dump(os.path.join(r, "shaders_vk.json"), {"parts": {"main": ["vsA"], "exe": ["container_00"], "fspx": [], "bvh": [],
                                                       "library": []}})
    dump(os.path.join(r, "index.json"), {"vsA": meta("vs")})
    dump(os.path.join(r, "exe", "index.json"), {"container_00": meta("vs")})
    write(os.path.join(r, "vsA.spv"), spv())
    write(os.path.join(r, "exe", "container_00.spv"), spv())


def run_main(args):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            rc = bsc.main(args)
        except SystemExit as e:
            rc = e.code
    return rc, out.getvalue(), err.getvalue()


class Names(unittest.TestCase):
    def test_vertex_shaders_of_every_part_sorted(self):
        with tempfile.TemporaryDirectory() as t:
            base = make_base(t)
            self.assertEqual(bsc.vs_names(base), ["vsA", "exe/container_00"])

    def test_missing_base_is_a_clear_error(self):
        with tempfile.TemporaryDirectory() as t:
            with self.assertRaises(bsc.Problem) as cm:
                bsc.vs_names(os.path.join(t, "nothing"))
            self.assertIn("base corpus", str(cm.exception))

    def test_subpart_without_an_index_is_skipped(self):
        with tempfile.TemporaryDirectory() as t:
            base = make_base(t)
            os.unlink(os.path.join(base, "fspx", "index.json"))
            self.assertEqual(bsc.vs_names(base), ["vsA", "exe/container_00"])


class LinkTree(unittest.TestCase):
    def test_mirror_with_spaces_exe_and_a_linked_folder(self):
        with tempfile.TemporaryDirectory() as t:
            pkg = os.path.join(t, "Game Package")
            write(os.path.join(pkg, "shaders.rpf"), b"rpf")
            write(os.path.join(pkg, "sub dir", "a.bin"), b"a")
            write(os.path.join(pkg, "Media", "deep", "b.bin"), b"b")
            os.symlink(os.path.join(pkg, "Media"), os.path.join(pkg, "MediaLink"))
            exe = os.path.join(t, "My Game.exe")
            write(exe, b"MZ")
            before = sorted(os.walk(pkg))
            stamp = os.stat(pkg).st_mtime_ns
            dst = os.path.join(t, "out dir", "game")
            made = bsc.link_tree(pkg, exe, dst)
            self.assertEqual(sorted(os.walk(pkg)), before, "the package folder must not change")
            self.assertEqual(os.stat(pkg).st_mtime_ns, stamp)
            self.assertEqual(rd(os.path.join(dst, "sub dir", "a.bin")), b"a")
            self.assertEqual(rd(os.path.join(dst, "Media", "deep", "b.bin")), b"b")
            self.assertTrue(os.path.islink(os.path.join(dst, "MediaLink")))
            self.assertEqual(rd(os.path.join(dst, bsc.EXE_NAME)), b"MZ")
            self.assertEqual(os.path.realpath(os.path.join(dst, bsc.EXE_NAME)), os.path.realpath(exe))
            self.assertGreaterEqual(made["links"] + made["hard"], 5)
            again = bsc.link_tree(pkg, exe, dst)           # a second call changes nothing and does not fail
            self.assertEqual(again["links"] + again["hard"], 0)

    def test_exe_already_in_the_package_is_not_replaced(self):
        with tempfile.TemporaryDirectory() as t:
            pkg = os.path.join(t, "pkg")
            write(os.path.join(pkg, "shaders.rpf"), b"rpf")
            write(os.path.join(pkg, bsc.EXE_NAME), b"own")
            other = os.path.join(t, "other.exe")
            write(other, b"other")
            dst = os.path.join(t, "game")
            bsc.link_tree(pkg, other, dst)
            self.assertEqual(rd(os.path.join(dst, bsc.EXE_NAME)), b"own")


class Commands(unittest.TestCase):
    def test_command_lines(self):
        p = bsc.Paths("/o", None)
        c = bsc.commands(p, "/py", 8)
        t = c["translate"]
        self.assertEqual(t[:3], ["/py", "-I", bsc.MAKE_GAME])
        for pair in (["--stages", "check,shaders"], ["--jobs", "8"], ["--game", "/o/game"], ["--work", "/o/work"]):
            self.assertEqual(t[t.index(pair[0]) + 1], pair[1])
        self.assertIn("--no-tui", t)
        r = c["retranslate"]
        self.assertEqual(r[r.index("--jobs") + 1], "3", "build_corpus.py refuses more than 3 jobs")
        self.assertEqual(r[r.index("--parts") + 1], "main,exe,fspx,bvh,library")
        self.assertEqual(r[r.index("--names") + 1], "/o/vs_names.txt")
        a = c["assemble"]
        self.assertEqual(a[a.index("--base") + 1], "/o/work/shaders/spirv")
        self.assertEqual(a[a.index("--out") + 1], "/o/apple/spirv")
        self.assertEqual(a[a.index("--retranslated") + 1], "/o/retrans")

    def test_work_folder_given(self):
        p = bsc.Paths("/o", "/w/corpus")
        self.assertFalse(p.own_work)
        self.assertEqual(p.base, "/w/corpus/shaders/spirv")


class LlvmMc(unittest.TestCase):
    def fake(self, folder, version, amd):
        path = os.path.join(folder, "llvm-mc-fake-%s-%s" % (version, amd))
        targets = "    aarch64    - AArch64 (little endian)\n" + ("    amdgcn     - AMD GCN GPUs\n" if amd else "") + \
                  "    x86-64     - 64-bit X86\n"
        write(path, "#!/bin/sh\ncat <<'EOF'\nLLVM (http://llvm.org/):\n  LLVM version %s.1.0\n  Optimized build.\n\n"
                    "  Registered Targets:\n%sEOF\n" % (version, targets))
        os.chmod(path, os.stat(path).st_mode | stat.S_IXUSR)
        return path

    def test_version_and_target_are_read_from_the_tool(self):
        with tempfile.TemporaryDirectory() as t:
            self.assertEqual(bsc.llvm_mc_info(self.fake(t, 21, True)), (21, True))
            self.assertEqual(bsc.llvm_mc_info(self.fake(t, 18, False)), (18, False))
            self.assertEqual(bsc.llvm_mc_info(os.path.join(t, "missing")), (None, False))

    def test_env_var_wins_when_good(self):
        with tempfile.TemporaryDirectory() as t:
            good = self.fake(t, 22, True)
            old = os.environ.get("LLVM_MC")
            os.environ["LLVM_MC"] = good
            try:
                self.assertEqual(bsc.find_llvm_mc(), (good, 22, True))
            finally:
                if old is None:
                    del os.environ["LLVM_MC"]
                else:
                    os.environ["LLVM_MC"] = old


class Refusals(unittest.TestCase):
    def test_dry_run_runs_and_writes_nothing(self):
        with tempfile.TemporaryDirectory() as t:
            pkg = os.path.join(t, "pkg")
            write(os.path.join(pkg, "shaders.rpf"), b"x")
            exe = os.path.join(t, "g.exe")
            write(exe, b"MZ")
            out = os.path.join(t, "out")
            rc, so, _ = run_main(["--package", pkg, "--exe", exe, "--out", out, "--dry-run"])
            self.assertFalse(os.path.exists(out), "a dry run must not create the output folder")
            self.assertIn("Plan:", so)
            self.assertIn("make_game.py", so)
            self.assertIn("Dry run: nothing was run.", so)
            self.assertIn(rc, (0, 2))

    def test_out_inside_the_package_is_refused(self):
        with tempfile.TemporaryDirectory() as t:
            pkg = os.path.join(t, "pkg")
            write(os.path.join(pkg, "shaders.rpf"), b"x")
            rc, _, err = run_main(["--package", pkg, "--exe", pkg, "--out", os.path.join(pkg, "out"), "--dry-run"])
            self.assertNotEqual(rc, 0)

    def test_foreign_non_empty_out_is_refused(self):
        with tempfile.TemporaryDirectory() as t:
            out = os.path.join(t, "out")
            write(os.path.join(out, "mine.txt"), "keep")
            rc, _, _ = run_main(["--work", os.path.join(t, "w"), "--out", out, "--only", "names"])
            self.assertNotEqual(rc, 0)
            self.assertTrue(os.path.isfile(os.path.join(out, "mine.txt")))

    def test_package_without_shaders_rpf_is_reported(self):
        with tempfile.TemporaryDirectory() as t:
            pkg = os.path.join(t, "pkg")
            os.makedirs(pkg)
            problems = bsc.preflight(argparse_ns(package=pkg, exe=None, out=os.path.join(t, "o"), work=None), ("translate",),
                                     say=lambda *_: None)
            self.assertTrue(any("no shaders.rpf" in p for p in problems))
            self.assertTrue(any("game executable" in p for p in problems))


def argparse_ns(**kw):
    import argparse
    return argparse.Namespace(**kw)


class EndToEnd(unittest.TestCase):
    """names -> assemble -> verify on a tiny corpus, with the repository's real assemble_corpus.py."""

    def test_assemble_and_verify(self):
        with tempfile.TemporaryDirectory() as t:
            work = os.path.join(t, "work")
            make_base(work)
            out = os.path.join(t, "out dir")
            write(os.path.join(out, bsc.MARKER), "x")
            make_retranslation(out)
            rc, so, err = run_main(["--work", work, "--out", out, "--only", "names,assemble,verify", "--verify-sample", "0"])
            self.assertEqual(rc, 0, so + err)
            self.assertEqual(rd(os.path.join(out, "vs_names.txt"), "r").split(), ["vsA", "exe/container_00"])
            spirv = os.path.join(out, "apple", "spirv")
            main_index = json.loads(rd(os.path.join(spirv, "index.json"), "r"))
            self.assertEqual(sorted(main_index), ["csC", "psB", "vsA"])
            self.assertNotIn("DenormPreserve", main_index["psB"]["capabilities"], "stripped metadata")
            # the vertex shader is the re-translation (hard link), the pixel shader is the stripped base
            self.assertTrue(os.path.samefile(os.path.join(spirv, "vsA.spv"), os.path.join(out, "retrans", "vsA.spv")))
            self.assertEqual(rd(os.path.join(spirv, "psB.spv")), spv())
            self.assertEqual(rd(os.path.join(spirv, "exe", "container_06.spv")), spv())
            self.assertTrue(os.path.isfile(os.path.join(spirv, "native_hashes.txt")))
            dxbc = os.path.join(out, "apple", "dxbc")
            self.assertEqual(sorted(os.listdir(dxbc)), ["x.dxbc", "y.dxbc"])
            self.assertTrue(os.path.samefile(os.path.join(dxbc, "x.dxbc"), os.path.join(work, "shaders", "dxbc", "x.dxbc")))
            self.assertIn("the folder is complete", so)
            # a second run finds the finished corpus and does not touch it
            rc2, so2, _ = run_main(["--work", work, "--out", out, "--only", "assemble", "--verify-sample", "0"])
            self.assertEqual(rc2, 0)
            self.assertIn("already holds a finished corpus", so2)

    def test_unfinished_apple_folder_is_rebuilt(self):
        with tempfile.TemporaryDirectory() as t:
            work = os.path.join(t, "work")
            make_base(work)
            out = os.path.join(t, "out")
            write(os.path.join(out, bsc.MARKER), "x")
            make_retranslation(out)
            # a crashed assemble leaves an index.json but no shaders_vk.json
            dump(os.path.join(out, "apple", "spirv", "index.json"), {})
            rc, so, err = run_main(["--work", work, "--out", out, "--only", "assemble", "--verify-sample", "0"])
            self.assertEqual(rc, 0, so + err)
            self.assertTrue(os.path.isfile(os.path.join(out, "apple", "spirv", "shaders_vk.json")))

    def test_missing_vertex_retranslation_stops_with_the_tool_message(self):
        with tempfile.TemporaryDirectory() as t:
            work = os.path.join(t, "work")
            make_base(work)
            out = os.path.join(t, "out")
            write(os.path.join(out, bsc.MARKER), "x")
            make_retranslation(out)
            os.unlink(os.path.join(out, "retrans", "exe", "container_00.spv"))
            rc, so, err = run_main(["--work", work, "--out", out, "--only", "assemble", "--verify-sample", "0"])
            self.assertEqual(rc, 1)
            self.assertIn("vertex shader without an indexed re-translation", so + err)

    def test_verify_finds_a_broken_module_and_a_missing_container_folder(self):
        with tempfile.TemporaryDirectory() as t:
            work = os.path.join(t, "work")
            make_base(work)
            out = os.path.join(t, "out")
            write(os.path.join(out, bsc.MARKER), "x")
            make_retranslation(out)
            rc, *_ = run_main(["--work", work, "--out", out, "--only", "names,assemble", "--verify-sample", "0"])
            self.assertEqual(rc, 0)
            paths = bsc.Paths(out, work)
            write(os.path.join(paths.spirv, "psB.spv"), b"not spir-v at all")
            problems, counts = bsc.verify(paths, 0)
            self.assertTrue(any("not SPIR-V" in p for p in problems), problems)
            self.assertEqual(counts["main"], 3)
            import shutil
            shutil.rmtree(paths.dxbc)
            problems, _ = bsc.verify(paths, 0)
            self.assertTrue(any(".dxbc container" in p for p in problems), problems)


if __name__ == "__main__":
    unittest.main(verbosity=2)
