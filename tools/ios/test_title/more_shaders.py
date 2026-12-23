#!/usr/bin/env python3
"""A game folder with many shaders, to see the app make them: the test title's (package/), each time with other bytes behind the end of
the program, so that none is a copy of another.

  more_shaders.py COUNT FOLDER     writes it: the program and its shaders.rpf, nothing prepared
  more_shaders.py --check STORE    after the app has made them (from this folder, or from the test title's own two files): every text is
                                   the one a computer made, which is in package/. STORE is Library/Application Support/PortBeta/shaders
"""
import mmap
import os
import shutil
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [HERE, os.path.join(HERE, "..", "..", "..", "shaders_vk", "translator", "tools")]
import console_files as C  # noqa: E402
import fssm_unpack  # noqa: E402
import shader_carve  # noqa: E402

PACKAGE = os.path.join(HERE, "package")
TAIL = 36                                   # what fssm() writes behind the program's end, 16 bytes of it padding


def own_shaders():
    with open(os.path.join(PACKAGE, "shaders.rpf"), "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as archive:
        return list(shader_carve.carve(archive, lambda at: shader_carve.ENTRY.search(archive, at), []))


def write(count, folder):
    out, own = [], own_shaders()
    for n in range(count):
        row, data = own[n % len(own)]
        program = fssm_unpack.unpack(data)[0]
        program = program[:-TAIL] + n.to_bytes(16, "little") + program[-TAIL + 16:]
        signatures = [C.part(name.encode(), data[at:at + size]) for name, (at, size) in shader_carve.parts(data).items() if name in ("ISG1", "OSG1")]
        out.append(("Example_%04d" % n, C.container(program, row["stage"], *signatures)))
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, "shaders.rpf"), "wb") as f:
        f.write(C.archive(out))
    shutil.copy(os.path.join(PACKAGE, "test_title.exe"), folder)


def texts(metal):
    """name of a shader: (its row without the file names, its Metal text)"""
    out = {}
    with open(os.path.join(metal, "runs", "main", "manifest.tsv")) as f:
        for line in f:
            if not line.startswith("#"):
                name, _, stage, entry, path, *use = line.rstrip("\n").split("\t")
                with open(os.path.join(metal, path), "rb") as text:
                    data = text.read()
                assert data[:4] == b"MSLZ"
                out[name] = (stage, entry, use), zlib.decompress(data[8:])
                assert len(out[name][1]) == struct.unpack_from("<I", data, 4)[0]
    return out


def check(store):
    names = [row["name"] for row, _ in own_shaders()]
    package, made = texts(os.path.join(PACKAGE, "shaders", "apple", "metal")), texts(os.path.join(store, "apple", "metal"))
    with open(os.path.join(store, "maker", "order.txt")) as f:
        listed = f.read().split()
    source = lambda name: name if name in package else names[int(name.rsplit("_", 1)[1]) % len(names)]
    wrong = [n for n in made if made[n] != package[source(n)]]
    print("%d shaders listed, %d made by the app, %d of them unlike the computer's" % (len(listed), len(made), len(wrong)))
    return 0 if made and len(made) == len(listed) and not wrong else 1


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    sys.exit(check(sys.argv[2]) if sys.argv[1] == "--check" else write(int(sys.argv[1]), sys.argv[2]))
