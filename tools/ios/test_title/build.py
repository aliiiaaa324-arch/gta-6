#!/usr/bin/env python3
"""Builds package/, a small game folder of our own that the app imports and plays like the real one, to test the whole way from Play to
a picture without game files. It holds no game data: title.c is the program, rdna2/ its shaders.

  build.py            compiles everything into package/ (needs clang, lld-link, llvm-lib, llvm-mc, llvm-objcopy, SPIRV-Cross)
  build.py --check    only says whether package/ was built from the sources as they are now (no tools needed; CI runs it)
  build.py --zip F    also packs the program and its shaders.rpf, what a copy of a game has, as a ZIP to import on a phone;
                      with --prepared the folder shaders/ too

package/ has the shape of a prepared game folder: the .exe beside shaders.rpf, with the shaders in the console's instruction set and
containers (title_shaders.py), and shaders/apple with what tools/ios/build_shader_corpus.py makes from a real copy, here made by the
phone's own shader maker (ios/ShaderMaker): spirv/index.json, native_hashes.txt naming containers in dxbc/, and the Metal texts.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path.insert(0, HERE)
import console_files  # noqa: E402
import title_shaders  # noqa: E402

PACKAGE = os.path.join(HERE, "package")
EXE, STAMP = "test_title.exe", "built_from.txt"
IMAGE_BASE = 0x150000000  # above the first 4 GiB, which an iOS process can never map
IMPORTS = {
    "KERNEL32.dll": ["AcquireSRWLockExclusive", "CreateEventA", "CreateSemaphoreW", "CreateThread", "ExitProcess", "GetCommandLineA",
                     "GetTickCount64", "OutputDebugStringA", "ReleaseSRWLockExclusive", "ReleaseSemaphore", "SetEvent", "SwitchToThread",
                     "WaitForSingleObject"],
    "USER32.dll": ["CreateWindowExA", "DefWindowProcA", "DispatchMessageA", "PeekMessageA", "RegisterClassExA", "ShowWindow",
                   "TranslateMessage"],
    "d3d12_xs.dll": ["D3D12ConfigureVirtualMemoryX", "D3D12SerializeRootSignature", "D3D12XboxCreateDevice"],
    "xmem.dll": ["XMemAllocatePhysicalPages", "XMemMapPhysicalPages", "XMemVirtualAlloc"],
}
NATIVE = {"TriangleVs", "TrianglePs", "QuadVs", "QuadPs"}  # the program names these by the digest of their container
PROGRAMS = set(title_shaders.SHADERS) - {"TriangleVs", "TrianglePs"}  # and these by their program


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
    for name in title_shaders.SHADERS:
        if name in NATIVE:
            text += c_bytes("k%sDigest" % name, console_files.digest(title_shaders.program(name)))
        if name in PROGRAMS:
            text += c_bytes("k%sProgram" % name, title_shaders.program(name))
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


def build_shaders(work, package):
    """shaders.rpf and, made from it as on the phone, shaders/apple in the shape a computer gives it."""
    with open(os.path.join(package, "shaders.rpf"), "wb") as f:
        f.write(console_files.archive([(name, title_shaders.container(name)) for name in title_shaders.SHADERS]))
    os.environ["SHADERC_SPIRV_CROSS"] = tool(["spirv-cross"], "SHADERC_SPIRV_CROSS")
    sys.path.insert(0, os.path.join(ROOT, "ios", "ShaderMaker"))
    import maker
    store = maker.Store(os.path.join(work, "store"))
    maker.prepare(package, "", store.folder)
    worker = maker.Maker(store.folder)
    made = {name: worker.make(name) for name in title_shaders.SHADERS}
    failed = {name: r["error"] for name, r in made.items() if r["status"] != "ok"}
    if failed:
        raise SystemExit("not every shader could be made: %s" % failed)
    apple = os.path.join(package, "shaders", "apple")
    shutil.copytree(store.dxbc, os.path.join(apple, "dxbc"))
    shutil.copytree(store.metal, os.path.join(apple, "metal"))
    os.makedirs(os.path.join(apple, "spirv"))
    for name in ("native_hashes.txt", "wave64_emulate.txt"):
        shutil.copy(os.path.join(store.spirv, name), os.path.join(apple, "spirv", name))
    with open(os.path.join(apple, "spirv", "index.json"), "w") as f:
        json.dump({name: r["entry"] for name, r in made.items()}, f, indent=1)
        f.write("\n")


def digest_of(paths):
    h = hashlib.sha256()
    for p in paths:
        with open(p, "rb") as f:
            h.update(hashlib.sha256(f.read().replace(b"\r\n", b"\n")).digest())
    return h.hexdigest()


def sources():
    folder = os.path.join(HERE, "rdna2")
    return digest_of([os.path.join(HERE, n) for n in ("build.py", "console_files.py", "title.c", "title_shaders.py")] +
                     [os.path.join(folder, n) for n in sorted(os.listdir(folder))])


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
        os.makedirs(out)
        build_program(work, out)
        build_shaders(work, out)
        with open(os.path.join(out, STAMP), "w") as f:
            f.write(stamp(out))
        shutil.rmtree(PACKAGE, ignore_errors=True)
        shutil.copytree(out, PACKAGE)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--zip")
    ap.add_argument("--prepared", action="store_true")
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
                    path = os.path.relpath(os.path.join(folder, n), PACKAGE)
                    if a.prepared or path in (EXE, "shaders.rpf"):
                        z.write(os.path.join(PACKAGE, path), os.path.join("Pocket VI test title", path))
    print("package: %d files, %d bytes" % (len(contents(PACKAGE)), sum(os.path.getsize(os.path.join(d, n)) for d, _, ns in os.walk(PACKAGE) for n in ns)))


if __name__ == "__main__":
    main()
