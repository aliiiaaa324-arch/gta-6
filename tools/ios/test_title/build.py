#!/usr/bin/env python3
"""Builds package/, a small game folder of our own that the app imports and plays like the real one, to test the whole way from Play to
a picture without game files. It holds no game data: title.c is the program, shaders/ its shaders.

  build.py            compiles everything into package/ (needs clang, lld-link, llvm-lib, glslangValidator, spirv-val, SPIRV-Cross)
  build.py --check    only says whether package/ was built from the sources as they are now (no tools needed; CI runs it)
  build.py --zip F    also packs the folder as a ZIP to import on a phone

package/ has the shape of a prepared game folder: the .exe beside shaders.rpf (here a line of text), and shaders/apple with what
tools/ios/build_shader_corpus.py makes from a real copy: spirv/index.json with the modules, native_hashes.txt naming containers in
dxbc/, and metal/ with the Metal texts. A shader's program is the four letters of the console's format and our name for it: the engine
only takes its SHA-256 to find the translation.
"""
import argparse
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
PACKAGE = os.path.join(HERE, "package")
EXE, STAMP = "test_title.exe", "built_from.txt"
IMAGE_BASE = 0x150000000  # above the first 4 GiB, which an iOS process can never map
IMPORTS = {
    "KERNEL32.dll": ["CreateEventA", "ExitProcess", "GetCommandLineA", "GetTickCount64", "OutputDebugStringA", "WaitForSingleObject"],
    "USER32.dll": ["CreateWindowExA", "DefWindowProcA", "DispatchMessageA", "PeekMessageA", "RegisterClassExA", "ShowWindow",
                   "TranslateMessage"],
    "d3d12_xs.dll": ["D3D12ConfigureVirtualMemoryX", "D3D12SerializeRootSignature", "D3D12XboxCreateDevice"],
}
LITERAL_SAMPLER = [0x92, 0x00FFF000, 0x00500000, 0]  # shaders/bindless.glsl
# name: (source, stage of the engine, reads the tables of set 0, named by a container's digest instead of its program)
SHADERS = {
    "FullscreenVs": ("fullscreen.vert", "vs", False, False),
    "BackgroundPs": ("background.frag", "ps", False, False),
    "TriangleVs": ("triangle.vert", "vs", False, True),
    "TrianglePs": ("triangle.frag", "ps", False, True),
    "QuadVs": ("quad.vert", "vs", False, False),
    "QuadPs": ("quad.frag", "ps", True, False),
    "WavesCs": ("waves.comp", "cs", True, False),
}


def program(name):
    return b"FSSM" + ("GTA VI Port test title: " + name).encode()


def container(name):
    """The shader's container and its digest: a HASH part, and a DXIL part whose XDAT entry 0x0D is the packed program."""
    packed = zlib.compress(program(name), 9)
    blob = b"XBCH" + struct.pack("<5I", 0, 0, 0, len(program(name)), len(packed)) + packed
    dxil = b"XDAT" + struct.pack("<2I", 1, 0) + struct.pack("<3I", 0x0D, 24, len(blob)) + blob
    dxil += b"\0" * (-len(dxil) % 4)
    digest = hashlib.sha256(program(name)).digest()[:16]
    parts = [b"HASH" + struct.pack("<2I", 20, 0) + digest, b"DXIL" + struct.pack("<I", len(dxil)) + dxil]
    at, offsets = 32 + 4 * len(parts), []
    for p in parts:
        offsets.append(at)
        at += len(p)
    head = b"DXBC" + digest + struct.pack("<3I", 1, at, len(parts)) + struct.pack("<%dI" % len(parts), *offsets)
    return head + b"".join(parts), digest


def tool(names, variable=None):
    found = os.environ.get(variable or "") or next(filter(None, map(shutil.which, names)), None)
    if not found:
        raise SystemExit("build.py needs one of: " + ", ".join(names))
    return found


def run(command, **options):
    r = subprocess.run(command, capture_output=True, text=True, **options)
    if r.returncode:
        raise SystemExit("%s failed (%d):\n%s%s" % (" ".join(command[:3]), r.returncode, r.stdout, r.stderr))
    return r.stdout


def c_bytes(name, data):
    return "static const u8 %s[] = {%s};\n" % (name, ", ".join(map(str, data)))


def build_program(work, out):
    text = ""
    for name, (_, _, _, native) in SHADERS.items():
        if native:
            text += c_bytes("k%sDigest" % name, container(name)[1])
        else:
            text += c_bytes("k%sProgram" % name, program(name))
            text += "static const Bytecode k%s = {k%sProgram, sizeof k%sProgram};\n" % (name, name, name)
    with open(os.path.join(work, "programs.inc"), "w") as f:
        f.write(text)
    libraries = []
    for dll, names in IMPORTS.items():
        definition, library = (os.path.join(work, dll + e) for e in (".def", ".lib"))
        with open(definition, "w") as f:
            f.write("LIBRARY %s\nEXPORTS\n%s\n" % (dll, "\n".join(names)))
        run([tool(["llvm-lib-18", "llvm-lib"]), "/def:" + definition, "/machine:x64", "/out:" + library])
        libraries.append(library)
    objects = os.path.join(work, "title.obj")
    run([tool(["clang-18", "clang"]), "--target=x86_64-pc-windows-msvc", "-std=c11", "-O2", "-ffreestanding", "-fno-builtin",
         "-fno-stack-protector", "-mno-stack-arg-probe", "-Wall", "-Wextra", "-Wno-missing-field-initializers", "-Werror", "-I", work,
         "-c", os.path.join(HERE, "title.c"), "-o", objects])
    run([tool(["lld-link-18", "lld-link"]), "/nologo", "/entry:start", "/subsystem:windows", "/nodefaultlib", "/Brepro",
         "/base:0x%x" % IMAGE_BASE, "/out:" + os.path.join(out, EXE), objects] + libraries)


def build_modules(spirv, dxbc):
    os.makedirs(spirv)
    os.makedirs(dxbc)
    source = lambda name: open(os.path.join(HERE, "shaders", name)).read()
    index, hashes = {}, "# native_pso_hashes 1\n"
    for name, (path, stage, tables, native) in SHADERS.items():
        module, text = os.path.join(spirv, name + ".spv"), os.path.join(spirv, path)
        with open(text, "w") as f:
            f.write(source("common.glsl") + (source("bindless.glsl") if tables else "") + source(path))
        run([tool(["glslangValidator"]), "-V", "-g0", "--target-env", "vulkan1.2", "-DROOT=%d" % (4 if stage == "cs" else 8), text,
             "-o", module])
        os.remove(text)
        run([tool(["spirv-val"]), "--target-env", "vulkan1.2", module])
        index[name] = {"stage": stage, "spv": name + ".spv", "fssm_sha256": hashlib.sha256(program(name)).hexdigest(),
                       "push_constant_bytes": 144, "uses_code_base": False, "input_signature": []}
        if tables:
            index[name].update(bindings=[0, 1, 2, 8], literal_samplers=[LITERAL_SAMPLER] if stage == "ps" else [])
        if stage == "cs":
            index[name].update(local_size=[8, 8, 1], lds_bytes=0)
        if native:
            data, digest = container(name)
            with open(os.path.join(dxbc, name + ".dxbc"), "wb") as f:
                f.write(data)
            hashes += "%s\t%s\t../dxbc/%s.dxbc\n" % (digest.hex(), stage, name)
    with open(os.path.join(spirv, "index.json"), "w") as f:
        json.dump(index, f, indent=1)
        f.write("\n")
    with open(os.path.join(spirv, "native_hashes.txt"), "w") as f:
        f.write(hashes)


def build_texts(spirv, work, metal):
    """The Metal texts, made by the game's own tools (shaderc_msl) and copied without their working files."""
    store, tools = os.path.join(work, "store"), os.path.join(ROOT, "shaderc_msl", "tools")
    os.makedirs(os.path.join(store, "pipelines"))
    pairs = os.path.join(store, "pipelines", "pairs.json")
    draws = [{"vs": "FullscreenVs", "ps": "BackgroundPs"}, {"vs": "TriangleVs", "ps": "TrianglePs"}, {"vs": "QuadVs", "ps": "QuadPs"}]
    with open(pairs, "w") as f:
        json.dump({"graphics": draws, "compute": [{"cs": "WavesCs"}], "digest_aliases": {}}, f)
    environment = dict(os.environ, SHADERC_SPIRV_CROSS=tool(["spirv-cross"], "SHADERC_SPIRV_CROSS"))
    run([sys.executable, "-B", os.path.join(tools, "mesh_fit.py"), "--spirv-dir", spirv, "--pairs", pairs, "--out",
         os.path.join(store, "mesh"), "--jobs", "2"], env=environment)
    run([sys.executable, "-B", os.path.join(tools, "batch.py"), "--spirv-dir", spirv, "--build", store, "--jobs", "4", "--extra-dirs",
         "", "--runtime-logs", "", "--text"], env=environment)
    manifest = os.path.join("runs", "main", "manifest.tsv")
    rows = [line.split("\t") for line in open(os.path.join(store, manifest)) if not line.startswith("#")]
    if {r[0] for r in rows} != set(SHADERS):
        raise SystemExit("the text store has not every shader: " + ", ".join(sorted(set(SHADERS) - {r[0] for r in rows})))
    for path in [manifest] + [r[4] for r in rows]:
        os.makedirs(os.path.dirname(os.path.join(metal, path)), exist_ok=True)
        shutil.copyfile(os.path.join(store, path), os.path.join(metal, path))


def digest_of(paths):
    h = hashlib.sha256()
    for p in paths:
        with open(p, "rb") as f:
            h.update(hashlib.sha256(f.read().replace(b"\r\n", b"\n")).digest())
    return h.hexdigest()


def sources():
    folder = os.path.join(HERE, "shaders")
    return digest_of([os.path.join(HERE, "build.py"), os.path.join(HERE, "title.c")] + [os.path.join(folder, n) for n in sorted(os.listdir(folder))])


def contents(package):
    """Every file of the package but the stamp: name and SHA-256."""
    out = []
    for folder, _, names in os.walk(package):
        for n in names:
            path = os.path.join(folder, n)
            with open(path, "rb") as f:
                out.append("%s  %s" % (hashlib.sha256(f.read()).hexdigest(), os.path.relpath(path, package).replace(os.sep, "/")))
    return sorted((line for line in out if not line.endswith("  " + STAMP)), key=lambda line: line[66:])


def stamp(package):
    return "\n".join(["sources  " + sources()] + contents(package)) + "\n"


def build():
    with tempfile.TemporaryDirectory() as work:
        out = os.path.join(work, "package")
        apple = os.path.join(out, "shaders", "apple")
        os.makedirs(apple)
        with open(os.path.join(out, "shaders.rpf"), "w") as f:
            f.write("Not a game archive: a placeholder of the GTA VI Port test title (tools/ios/test_title).\n")
        build_program(work, out)
        build_modules(os.path.join(apple, "spirv"), os.path.join(apple, "dxbc"))
        build_texts(os.path.join(apple, "spirv"), work, os.path.join(apple, "metal"))
        with open(os.path.join(out, STAMP), "w") as f:
            f.write(stamp(out))
        shutil.rmtree(PACKAGE, ignore_errors=True)
        shutil.copytree(out, PACKAGE)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--zip")
    a = ap.parse_args()
    if not a.check:
        build()
    try:
        with open(os.path.join(PACKAGE, STAMP)) as f:
            current = f.read() == stamp(PACKAGE)
    except OSError:
        current = False
    if not current:
        raise SystemExit("tools/ios/test_title/package is not what build.py makes of the sources: run it and commit the result")
    if a.zip:
        with zipfile.ZipFile(a.zip, "w", zipfile.ZIP_DEFLATED) as z:
            for folder, _, names in sorted(os.walk(PACKAGE)):
                for n in sorted(names):
                    path = os.path.join(folder, n)
                    z.write(path, os.path.join("GTA VI Port test title", os.path.relpath(path, PACKAGE)))
    print("package: %d files, %d bytes" % (len(contents(PACKAGE)), sum(os.path.getsize(os.path.join(d, n)) for d, _, ns in os.walk(PACKAGE) for n in ns)))


if __name__ == "__main__":
    main()
