#!/usr/bin/env python3
"""The --text store of tools/batch.py (the iPhone's shaders), built from a synthetic corpus (synth_corpus.py) on any computer.

  text_store_test.py [--keep DIR] [--reader BIN] [--metal]

Needs SPIRV-Cross with MSL mesh shaders, glslangValidator and SPIRV-Tools (SHADERC_SPIRV_CROSS, SHADERC_GLSLANG, SHADERC_SPIRV_AS,
_DIS, _VAL name them; else PATH). --reader: d3d12_metal/tests/msl_text_test, the engine's own loader, run on the store. --metal (a
Mac with Xcode): Apple's compiler takes every text for the iPhone. --keep: leave the corpus and the store in DIR."""
import argparse
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
TOOLS = os.path.join(ROOT, "shaderc_msl", "tools")
for var, name in (("SPIRV_CROSS", "spirv-cross"), ("SPIRV_AS", "spirv-as"), ("SPIRV_DIS", "spirv-dis"), ("SPIRV_VAL", "spirv-val"),
                  ("GLSLANG", "glslangValidator")):
    os.environ.setdefault("SHADERC_" + var, shutil.which(name) or name)
sys.path[:0] = [HERE, TOOLS, os.path.join(ROOT, "d3d12_metal", "tools")]
import mesh_tg_pack  # noqa: E402
import synth_corpus  # noqa: E402

checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    failed += not ok
    print("%s %s" % ("ok  " if ok else "FAIL", what))


def tool(name, *args):
    r = subprocess.run([sys.executable, "-I", "-B", os.path.join(TOOLS, name), *args], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit("%s failed:\n%s" % (name, (r.stdout + r.stderr)[-3000:]))
    return r.stdout


def build(work):
    spirv, store = os.path.join(work, "shaders", "spirv"), os.path.join(work, "store")
    synth_corpus.write(os.path.join(work, "shaders"))
    os.makedirs(os.path.join(store, "pipelines"), exist_ok=True)
    pairs = os.path.join(store, "pipelines", "pairs.json")
    json.dump(synth_corpus.pairs(), open(pairs, "w"))
    tool("mesh_fit.py", "--spirv-dir", spirv, "--pairs", pairs, "--out", os.path.join(store, "mesh"), "--jobs", "2")
    return batch(spirv, store)


def batch(spirv, store):
    tool("batch.py", "--spirv-dir", spirv, "--build", store, "--jobs", "4", "--extra-dirs", "", "--runtime-logs", "", "--text")
    return store


def rows(store):
    lines = open(os.path.join(store, "runs", "main", "manifest.tsv"), newline="").read().split("\n")
    return lines[0], {f[0]: f for f in (l.split("\t") for l in lines[1:] if l and not l.startswith("#"))}


def text(store, path):
    b = open(os.path.join(store, path), "rb").read()
    t = zlib.decompress(b[8:])
    assert b[:4] == b"MSLZ" and struct.unpack("<I", b[4:8])[0] == len(t), path
    return t.decode()


def check_store(store):
    head, man = rows(store)
    check(head == "# shaderc_msl manifest v3 hash=fnv1a_fmix32 root=../..", "the manifest's first line names the descriptor hash")
    check(set(man) == set(synth_corpus.SHADERS), "a row for every shader (%d)" % len(man))
    check(all(len(f) == 29 for f in man.values()), "29 columns in every row")
    t = {n: text(store, f[4]) for n, f in man.items()}
    check(all("main0(" in x for x in t.values()), "every text unpacks and has the entry main0")
    check(all(t[n].count("spvDescriptorFmix32(") == 2 for n in ("synth_ps_texture", "synth_cs")),
          "the descriptor lookup hashes with fnv1a_fmix32")
    check(man["synth_ps_texture"][6] == "0:1,1:2,2:3" and man["synth_cs"][6] == "0:1,1:2,2:3,8:9", "the bindless tables' slots")

    ids = t["synth_ps_ids"]
    variant = ids[ids.find("\nnamespace ofu\n{"):]
    check("fragment main0_ofu_out main0_ofu(" in variant and re.search(r"uint4 \w+ \[\[color\(1\)\]\];", variant) is not None,
          "the integer-output entry of a pixel shader is in its text, in a namespace of its own")
    check(ids.count("#include <metal_stdlib>") == 1, "and does not repeat the module's head")

    route = {n[9:]: f[10] for n, f in man.items() if f[2] == "ms"}
    check(route == {"small": "hw", "full": "hw", "dead": "hw", "wide": "split64", "block": "split64"},
          "mesh routes from the size model: %s" % route)
    left = mesh_tg_pack.tg_bytes(t["synth_ms_full"])[0]
    check("private_mesh_outputs" in man["synth_ms_full"][8] and left < 1024,
          "outputs over 32 KiB of threadgroup memory are kept in thread variables (%d bytes left)" % left)
    check("drop_outputs" in man["synth_ms_dead"][8] and t["synth_ms_dead"].count("[[user(locn") == 4,
          "outputs no pixel shader reads are gone")
    for name, vertex in (("synth_ms_wide", 25 * 16), ("synth_ms_block", 28 * 16)):
        f = man[name]
        split, vmax, pmax = text(store, f[11]), int(f[14]), int(f[15])
        tg, mesh = mesh_tg_pack.tg_bytes(split)[0], vmax * vertex + 19.75 * pmax  # STATUS.md, "Total mesh size"
        check("mesh<spvPerVertex, spvPerPrimitive, %d, %d," % (vmax, pmax) in split and 64 <= vmax < 128 and f[13] == "3",
              "%s: the split variant declares its %d vertices and %d primitives" % (name, vmax, pmax))
        check(tg < 4096 and mesh <= 32768, "and is inside Metal's limits (threadgroup %d, mesh %d bytes)" % (tg, mesh))
        check(all(split.count(x) == 1 for x in ("const uint spvVI = spvVS;", "const uint spvPI = spvPS;",
                                                "spvMesh.set_vertex(spvVI, spvV);", "spvMesh.set_primitive(spvPI, spvP);")),
              "each lane copies its own vertex and primitive to their slots")
        check("[[object" in text(store, f[12]), "its object stage is a text too")
    return {f[i] for f in man.values() for i in (4, 11, 12) if f[i] != "-"}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--keep")
    ap.add_argument("--reader")
    ap.add_argument("--metal", action="store_true")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        work = os.path.abspath(a.keep) if a.keep else tmp
        store = build(work)
        files = check_store(store)
        manifest = os.path.join(store, "runs", "main", "manifest.tsv")
        first = open(manifest).read()
        shutil.rmtree(os.path.join(store, "runs"))
        batch(os.path.join(work, "shaders", "spirv"), store)
        check(open(manifest).read() == first, "a second build gives the same manifest")
        left = [f for _, _, fs in os.walk(store) for f in fs if f.endswith((".metal", ".spv", ".part", ".metallib"))]
        check(not left, "no intermediate file is left (%s)" % left[:3])
        if a.reader:
            r = subprocess.run([a.reader, manifest], capture_output=True, text=True)
            sys.stdout.write(r.stdout + r.stderr)
            check(r.returncode == 0, "the engine's loader reads the store")
        if a.metal:
            for path in sorted(files):
                src = os.path.join(tmp, "m.metal")
                open(src, "w").write(text(store, path))
                for sdk in ("iphoneos", "macosx"):
                    r = subprocess.run(["xcrun", "-sdk", sdk, "metal", "-std=metal3.1", "-w", "-c", src, "-o", src + ".air"],
                                       capture_output=True, text=True)
                    check(r.returncode == 0, "Apple's compiler for %s takes %s %s" % (sdk, path[7:19], r.stderr[-600:]))
    print("text_store_test: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
