#!/usr/bin/env python3
"""Compiles the Metal texts of shader stores with Xcode's compiler for the iPhone, as iOS compiles them when the engine asks for them
(metal/src/mtl_device.mm: Metal 3.1, fast math). On a Mac: compile_msl.py STORE...   (STORE: a folder with metal/ or apple/metal in it)"""
import concurrent.futures
import glob
import os
import subprocess
import sys
import tempfile
import zlib


def compile_text(path, out):
    with open(path, "rb") as f:
        text = zlib.decompress(f.read()[8:])
    base = os.path.join(out, os.path.basename(path).split(".")[0])
    with open(base + ".metal", "wb") as f:
        f.write(text)
    r = subprocess.run(["xcrun", "-sdk", "iphoneos", "metal", "-std=metal3.1", "-ffast-math", "-w", "-c", base + ".metal", "-o", base + ".air"],
                       capture_output=True, text=True, timeout=300)
    return path, len(text), r.returncode, r.stdout + r.stderr


def main(stores):
    paths = sorted({p for s in stores for p in glob.glob(os.path.join(s, "**", "cas", "*", "*.mslz"), recursive=True)})
    with tempfile.TemporaryDirectory() as out, concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        results = list(pool.map(lambda p: compile_text(p, out), paths))
    refused = [r for r in results if r[2]]
    for path, size, _, said in refused:
        print("REFUSED %s (%d bytes)\n%s" % (path, size, said[:3000]))
    print("%d Metal texts, %d refused by the iPhone's Metal compiler" % (len(results), len(refused)))
    return 0 if results and not refused else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
