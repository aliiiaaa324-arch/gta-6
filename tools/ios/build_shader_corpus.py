#!/usr/bin/env python3
"""Build the folder of translated shaders from your own copy of the game, on a computer.

The iPhone app makes them itself while it is used (ios/ShaderMaker). A folder made here is ready at the first start, and has two things
the app does not make: the SPIR-V modules of the Vulkan renderer and history.bcph. The result is OUT/apple:

  apple/spirv    one SPIR-V module per shader with index.json, native_hashes.txt and wave64_emulate.txt: how both renderers
                 recognise the game's shaders (`LEONIDA_SHADERS`), and what the Vulkan one draws with
  apple/dxbc     the game's own DXBC containers, which native_hashes.txt names as ../dxbc/NAME.dxbc
  apple/metal    the same shaders as Metal source text, for the Metal renderer; the phone compiles each one when it is used
  apple/bcpack   history.bcph, without which the game's BC7 and BC6H textures cannot be unpacked

  1. translate   shaders_vk/translator/make_game.py --stages check,shaders      the base corpus (about 3 h and 22 GiB on the
                                                                                 M4 Pro the repository's authors used)
  2. names       every vertex shader of the base corpus, main part and the exe/fspx/bvh/library sub-parts
  3. retranslate shaders_vk/tools/build_corpus.py --names ...                    only those, with the Apple flags
                                                                                 (--apple-float-controls --vs-lane-from-ballot)
  4. assemble    shaders_vk/tools/assemble_corpus.py                             vertex shaders from step 3; every other
                                                                                 stage is the base module with the float-controls
                                                                                 preamble stripped (what the Apple flag changes)
  5. textures    shaders_vk/translator/tools/build_dstorage_history.py           fitted from the package's texture pools
  6. metal       shaderc_msl/tools: pipelines.py, mesh_fit.py, batch.py --text   from the base corpus; no Apple tool is used
  7. verify      counts, SPIR-V magic of every module, spirv-val on a sample, every file of apple/metal

Nothing is written to the game folder; the executable is only linked. No game data is read by anything but the repository's
own tools. This script is a wrapper: it adds no translation logic.

  build_shader_corpus.py --check                              what is missing on this computer (exit 2 when something is)
  build_shader_corpus.py --package DIR --exe FILE --out DIR --dry-run
  build_shader_corpus.py --package DIR --exe FILE --out DIR   [--jobs N] [--work DIR] [--clean]

--package is the folder that directly holds shaders.rpf; --exe is the game's executable (any name). --work reuses an existing
make_game work folder (for example `build/corpus/work` of tools/setup.sh on a Mac): make_game is not started then. When it
finishes, copy OUT/apple into the game folder you import on the phone.

Status: written on Linux and tested there on synthetic folders (tools/ios/test_build_shader_corpus.py) and on a macOS CI
runner; the translation itself has not been run on real game data by this wrapper. Windows is untested (links need Developer
Mode or an NTFS volume). Python 3.12 or newer, llvm-mc 21+ with the AMDGPU target, SPIRV-Tools (spirv-as, spirv-dis,
spirv-opt, spirv-val), a SPIRV-Cross that writes Metal mesh shaders and a C++20 compiler are needed; --check looks for each.
"""
from __future__ import annotations

import argparse
import glob
import json
import os
import random
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(os.path.dirname(HERE))
MAKE_GAME = os.path.join(PORT, "shaders_vk", "translator", "make_game.py")
BUILD_CORPUS = os.path.join(PORT, "shaders_vk", "tools", "build_corpus.py")
ASSEMBLE = os.path.join(PORT, "shaders_vk", "tools", "assemble_corpus.py")
TRANSLATOR_TOOLS = os.path.join(PORT, "shaders_vk", "translator", "tools")
MSL_TOOLS = os.path.join(PORT, "shaderc_msl", "tools")
EXE_NAME = "game_scarlett_master.exe"
SUBPARTS = ("exe", "fspx", "bvh", "library")
MARKER = ".gta6rt-shader-corpus"
MIN_FREE_GIB = 30           # make_game's own number for its shaders stage
COMFORT_FREE_GIB = 40
MIN_PYTHON = (3, 12)        # make_game.py's preflight
MIN_LLVM = 21               # make_game.py: "llvm-mc (LLVM 21+ with the AMDGPU target)"
STEPS = ("translate", "names", "retranslate", "assemble", "textures", "metal", "verify")
HISTORY_BYTES = 60936       # build_dstorage_history.py's profile
SPIRV_VAL_ARGS = ["--target-env", "vulkan1.2", "--allow-offset-texture-operand"]   # the translator's own validation call

# An object stage and nothing else: a SPIRV-Cross that cannot write Metal mesh pipelines refuses it.
MESH_PROBE = """OpCapability MeshShadingEXT
OpExtension "SPV_EXT_mesh_shader"
OpMemoryModel Logical GLSL450
OpEntryPoint TaskEXT %main "main" %payload
OpExecutionMode %main LocalSize 1 1 1
%void = OpTypeVoid
%fn = OpTypeFunction %void
%uint = OpTypeInt 32 0
%one = OpConstant %uint 1
%data = OpTypeStruct %uint
%ptr = OpTypePointer TaskPayloadWorkgroupEXT %data
%payload = OpVariable %ptr TaskPayloadWorkgroupEXT
%main = OpFunction %void None %fn
%entry = OpLabel
OpEmitMeshTasksEXT %one %one %one %payload
OpFunctionEnd
"""

HOMEBREW_DIRS = ["/opt/homebrew/bin", "/opt/homebrew/opt/llvm/bin", "/usr/local/bin", "/usr/local/opt/llvm/bin"]


class Problem(Exception):
    """A user-facing failure: printed without a traceback."""


# ---------------------------------------------------------------- tools

def tool_dirs():
    sdk = os.environ.get("VULKAN_SDK")
    dirs = [os.path.join(sdk, "bin")] if sdk else []
    dirs += HOMEBREW_DIRS
    dirs += sorted(glob.glob("/usr/lib/llvm-*/bin"), reverse=True)
    return [d for d in dirs if os.path.isdir(d)]


def find_tool(names, env_var=None):
    """A path to the first of `names` that exists: $env_var, PATH, then the usual Homebrew and Debian folders."""
    if env_var and os.environ.get(env_var):
        v = os.environ[env_var]
        found = shutil.which(v) or (v if os.path.isfile(v) else None)
        if found:
            return found
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    for d in tool_dirs():
        for n in names:
            p = os.path.join(d, n)
            if os.path.isfile(p) and os.access(p, os.X_OK):
                return p
    return None


def llvm_mc_info(path):
    """(major version, has the AMDGPU target) of an llvm-mc, from its own --version text; (None, False) if it did not run."""
    try:
        r = subprocess.run([path, "--version"], capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return None, False
    text = r.stdout + r.stderr
    major = None
    for line in text.splitlines():
        if "LLVM version" in line:
            digits = line.split("LLVM version", 1)[1].strip().split(".", 1)[0]
            if digits.isdigit():
                major = int(digits)
            break
    targets = {t.split()[0] for t in text.splitlines() if t.startswith("    ") and t.split()}
    return major, ("amdgcn" in targets)


def find_llvm_mc():
    """(path, LLVM major version, has AMDGPU) of the best llvm-mc found: the first that is new enough and has the target, else the
    newest one that runs (so the check can say why it is not good enough), else None."""
    names = ["llvm-mc"] + ["llvm-mc-%d" % v for v in range(30, MIN_LLVM - 1, -1)]
    cands = [os.environ.get("LLVM_MC")] + [shutil.which(n) for n in names] + \
        [os.path.join(d, n) for d in tool_dirs() for n in names]
    seen, found = set(), []
    for c in cands:
        if not c or c in seen:
            continue
        seen.add(c)
        if not os.path.isfile(c):
            c2 = shutil.which(c)
            if not c2:
                continue
            c = c2
        major, amd = llvm_mc_info(c)
        if major is None:
            continue
        if major >= MIN_LLVM and amd:
            return (c, major, amd)
        found.append((c, major, amd))
    return max(found, key=lambda t: t[1]) if found else None


def writes_mesh_shaders(cross, spirv_as):
    """True when this SPIRV-Cross turns an object stage into Metal (releases before the Vulkan SDK of 2026 did not)."""
    with tempfile.TemporaryDirectory() as d:
        src, mod = os.path.join(d, "probe.spvasm"), os.path.join(d, "probe.spv")
        with open(src, "w") as f:
            f.write(MESH_PROBE)
        try:
            r = subprocess.run([spirv_as, "--target-env", "spv1.5", src, "-o", mod], capture_output=True, timeout=30)
            if r.returncode:
                return False
            r = subprocess.run([cross, mod, "--msl", "--msl-version", "30100"], capture_output=True, text=True, timeout=30)
        except (OSError, subprocess.SubprocessError):
            return False
    return r.returncode == 0 and "[[object" in r.stdout


def find_compiler():
    """What build_dstorage_history.py compiles its small trainer with."""
    if os.name == "nt":
        return shutil.which("cl")
    return shutil.which(os.environ.get("CXX", "c++"))


def python_ok(path):
    try:
        r = subprocess.run([path, "-c", "import sys; sys.exit(sys.version_info < %r)" % (MIN_PYTHON,)],
                           capture_output=True, timeout=30)
    except (OSError, subprocess.SubprocessError):
        return False
    return r.returncode == 0


def find_python():
    if sys.version_info >= MIN_PYTHON:
        return sys.executable
    for n in ["python3.15", "python3.14", "python3.13", "python3.12", "python3", "python"]:
        for p in [shutil.which(n)] + [os.path.join(d, n) for d in HOMEBREW_DIRS]:
            if p and os.path.isfile(p) and python_ok(p):
                return p
    return None


def free_gib(path):
    p = os.path.abspath(path)
    while not os.path.exists(p) and os.path.dirname(p) != p:
        p = os.path.dirname(p)
    return shutil.disk_usage(p).free / 2 ** 30


def links_work(folder):
    """(symlinks work, hard links work) in `folder`, tried for real with two scratch files that are removed again."""
    os.makedirs(folder, exist_ok=True)
    a, b, c = (os.path.join(folder, ".linktest-%d-%s" % (os.getpid(), s)) for s in "abc")
    sym = hard = False
    try:
        with open(a, "w") as f:
            f.write("x")
        try:
            os.symlink(a, b)
            sym = os.path.islink(b)
        except (OSError, NotImplementedError):
            pass
        try:
            os.link(a, c)
            hard = os.path.samefile(a, c)
        except (OSError, NotImplementedError):
            pass
    finally:
        for p in (a, b, c):
            try:
                os.unlink(p)
            except OSError:
                pass
    return sym, hard


def preflight(args, steps=STEPS, say=print):
    """Check what the chosen `steps` need. Returns the list of problems; each is a sentence that says how to fix it."""
    problems = []
    need_translate = "translate" in steps
    need_metal = "metal" in steps
    spirv_tools = (["spirv-as", "spirv-val"] if need_translate or "retranslate" in steps or need_metal else []) + \
        (["spirv-dis", "spirv-opt"] if need_metal else [])

    def ok(text):
        say("  ok       " + text)

    def bad(text, fix):
        say("  MISSING  " + text + " -> " + fix)
        problems.append(text + ": " + fix)

    if need_translate:
        py = find_python()
        if py:
            ok("Python %d.%d or newer (%s)" % (MIN_PYTHON + (py,)))
        else:
            bad("Python %d.%d or newer" % MIN_PYTHON,
                "macOS: brew install python; Windows: python.org; Debian/Ubuntu: apt install python3")
        mc = find_llvm_mc()
        if mc is None:
            bad("llvm-mc", "macOS: brew install llvm; Debian/Ubuntu: apt install llvm-21 (needs the AMDGPU target)")
        elif mc[1] < MIN_LLVM or not mc[2]:
            bad("llvm-mc %s is LLVM %s%s" % (mc[0], mc[1], "" if mc[2] else " without the AMDGPU target"),
                "LLVM %d or newer with AMDGPU (macOS: brew install llvm; then it is at /opt/homebrew/opt/llvm/bin/llvm-mc)" % MIN_LLVM)
        else:
            ok("llvm-mc %s (LLVM %d, AMDGPU target present)" % (mc[0], mc[1]))
    for t in spirv_tools:
        p = find_tool([t])
        if p:
            ok("%s (%s)" % (t, p))
        else:
            bad(t, "macOS: brew install spirv-tools; Debian/Ubuntu: apt install spirv-tools; or the Vulkan SDK")
    if need_metal:
        hint = "macOS: brew install spirv-cross; elsewhere the Vulkan SDK (vulkan.lunarg.com), 1.4.363 or newer"
        cross, spirv_as = find_tool(["spirv-cross"], "SHADERC_SPIRV_CROSS"), find_tool(["spirv-as"])
        if not cross:
            bad("spirv-cross", hint)
        elif spirv_as and not writes_mesh_shaders(cross, spirv_as):
            bad("spirv-cross %s is too old: it does not write Metal mesh shaders" % cross, hint)
        else:
            ok("spirv-cross (%s)" % cross)
    if "textures" in steps:
        cxx = find_compiler()
        if cxx:
            ok("C++ compiler (%s)" % cxx)
        else:
            bad("C++ compiler", "macOS: xcode-select --install; Debian/Ubuntu: apt install g++; Windows: run this from a "
                "Visual Studio developer prompt")
    for step, p in (("translate", MAKE_GAME), ("retranslate", BUILD_CORPUS), ("assemble", ASSEMBLE),
                    ("textures", os.path.join(TRANSLATOR_TOOLS, "build_dstorage_history.py")),
                    ("metal", os.path.join(MSL_TOOLS, "batch.py"))):
        name = os.path.basename(p)
        if step not in steps:
            continue
        if os.path.isfile(p):
            ok("repository tool " + name)
        else:
            bad("repository tool " + name, "run this from a complete checkout of the repository")
    out = getattr(args, "out", None)
    if out:
        free = free_gib(out)
        if need_translate and free < MIN_FREE_GIB and not getattr(args, "work", None):
            bad("free disk at %s is %.0f GiB" % (out, free), "at least %d GiB (make_game's own minimum); %d is comfortable" %
                (MIN_FREE_GIB, COMFORT_FREE_GIB))
        else:
            ok("free disk at %s: %.0f GiB" % (out, free))
        if os.path.isdir(os.path.dirname(os.path.abspath(out))) or os.path.isdir(out):
            try:
                sym, hard = links_work(out if os.path.isdir(out) else os.path.dirname(os.path.abspath(out)))
            except OSError as e:
                sym = hard = False
                say("  note     could not test links in %s: %s" % (out, e))
            if hard:
                ok("hard links work there (assemble_corpus.py needs them)")
            else:
                bad("hard links do not work in %s" % out, "use an APFS/NTFS/ext4 volume, not exFAT/FAT or a network share")
            if sym:
                ok("symbolic links work there")
            else:
                say("  note     symbolic links do not work there; the game folder will be hard-linked instead (same volume only)")
    package = getattr(args, "package", None) if need_translate or need_metal or "textures" in steps else None
    if package:
        if os.path.isfile(os.path.join(package, "shaders.rpf")):
            ok("game package %s holds shaders.rpf" % package)
        else:
            bad("game package %s has no shaders.rpf" % package, "--package is the folder that directly contains shaders.rpf")
    exe = getattr(args, "exe", None)
    if need_translate and (exe is not None or package):
        if exe and os.path.isfile(exe):
            ok("game executable %s" % exe)
        elif package and os.path.isfile(os.path.join(package, EXE_NAME)):
            ok("the package already holds %s" % EXE_NAME)
        else:
            bad("game executable %s" % (exe or "(not given)"), "--exe FILE: the game's executable file, any name")
    return problems


# ---------------------------------------------------------------- the pieces

def link_tree(package, exe, dst):
    """Mirror `package` into `dst` with links (never copies, never writes into `package`) and add `exe` as game_scarlett_master.exe."""
    package = os.path.abspath(package)
    made = {"dirs": 0, "links": 0, "hard": 0}
    os.makedirs(dst, exist_ok=True)

    def link(src, target):
        if os.path.lexists(target):
            return
        try:
            os.symlink(src, target)
            made["links"] += 1
        except (OSError, NotImplementedError):
            try:
                os.link(src, target)
                made["hard"] += 1
            except OSError as e:
                raise Problem("could not link %s into %s (%s): symbolic links need Developer Mode on Windows, hard links need "
                              "the same volume" % (src, target, e))

    for root, dirs, files in os.walk(package):
        rel = os.path.relpath(root, package)
        here = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(here, exist_ok=True)
        made["dirs"] += 1
        for d in list(dirs):
            if os.path.islink(os.path.join(root, d)):       # a linked folder is linked, not walked
                link(os.path.join(root, d), os.path.join(here, d))
                dirs.remove(d)
        for f in files:
            link(os.path.join(root, f), os.path.join(here, f))
    if exe and not os.path.lexists(os.path.join(dst, EXE_NAME)):
        link(os.path.abspath(exe), os.path.join(dst, EXE_NAME))
    return made


def inside(child, parent):
    """True when `child` is `parent` or below it (False for different drives)."""
    try:
        return os.path.commonpath([os.path.abspath(child), os.path.abspath(parent)]) == os.path.abspath(parent)
    except ValueError:
        return False


def load_json(path):
    with open(path) as f:
        return json.load(f)


def stage_names(spirv, wanted):
    """The shaders of make_game's corpus `spirv` whose index entry is `wanted`: bare names for the main part, "part/name" for the
    sub-parts. The order is sorted so two runs write the same list."""
    main_index = os.path.join(spirv, "index.json")
    if not os.path.isfile(main_index):
        raise Problem("%s is missing: the base corpus has not been made (step translate)" % main_index)
    names = sorted(n for n, m in load_json(main_index).items() if wanted(m))
    for part in SUBPARTS:
        p = os.path.join(spirv, part, "index.json")
        if os.path.isfile(p):
            names += sorted("%s/%s" % (part, n) for n, m in load_json(p).items() if wanted(m))
    return names


def vs_names(spirv):
    return stage_names(spirv, lambda m: m.get("stage") == "vs")


def wave64_mesh_names(spirv):
    return stage_names(spirv, lambda m: m.get("stage") == "ms" and m.get("wave64_emulated"))


def write_lines(path, lines):
    tmp = path + ".tmp"
    with open(tmp, "w") as f:
        f.write("\n".join(lines) + "\n")
    os.replace(tmp, path)


class Paths:
    def __init__(self, out, work=None):
        self.out = os.path.abspath(out)
        self.own_work = work is None
        self.work = os.path.abspath(work) if work else os.path.join(self.out, "work")
        self.game = os.path.join(self.out, "game")
        self.make_out = os.path.join(self.out, "make_game-out")
        self.retrans = os.path.join(self.out, "retrans")
        self.names = os.path.join(self.out, "vs_names.txt")
        self.lanes = os.path.join(self.out, "lanes")
        self.lanes_names = os.path.join(self.out, "ms_names.txt")
        self.apple = os.path.join(self.out, "apple")
        self.spirv = os.path.join(self.apple, "spirv")
        self.dxbc = os.path.join(self.apple, "dxbc")
        self.metal = os.path.join(self.apple, "metal")
        self.history = os.path.join(self.apple, "bcpack", "history.bcph")
        self.metal_work = os.path.join(self.out, "metal-work")
        self.pairs = os.path.join(self.metal_work, "pipelines", "pairs.json")
        self.history_tree = os.path.join(self.out, "bcpack-tree")
        self.base = os.path.join(self.work, "shaders", "spirv")
        self.log = os.path.join(self.out, "shader-corpus.log")
        self.state = os.path.join(self.out, "state")


def commands(paths, py, jobs, package=None):
    """The tool invocations, as argument lists (what --dry-run prints and what a run executes)."""
    package = package or paths.game
    parts = [d for d in SUBPARTS if os.path.isfile(os.path.join(paths.base, d, "index.json"))]
    return {
        "translate": [py, "-I", MAKE_GAME, "--game", paths.game, "--out", paths.make_out, "--work", paths.work,
                      "--stages", "check,shaders", "--jobs", str(jobs), "--no-tui"],
        "retranslate": [py, "-I", BUILD_CORPUS, "--work", paths.work, "--out", paths.retrans, "--parts",
                        "main," + ",".join(SUBPARTS), "--names", paths.names, "--jobs", str(min(jobs, 3))],
        "assemble": [py, "-I", ASSEMBLE, "--base", paths.base, "--out", paths.spirv, "--retranslated", paths.retrans],
        "textures": [py, "-I", "-B", os.path.join(paths.history_tree, "tools", "build_dstorage_history.py"), package,
                     "--out", paths.history, "--if-needed"],
        "pairs": [py, "-I", os.path.join(MSL_TOOLS, "pipelines.py"), "--rpf", os.path.join(package, "shaders.rpf"),
                  "--dxbc-dir", os.path.join(paths.work, "shaders", "dxbc"), "--out", os.path.dirname(paths.pairs)],
        "mesh sizes": [py, "-I", os.path.join(MSL_TOOLS, "mesh_fit.py"), "--spirv-dir", paths.base, "--pairs", paths.pairs,
                       "--out", os.path.join(paths.metal_work, "mesh"), "--jobs", str(jobs)],
        "mesh lanes": [py, "-I", BUILD_CORPUS, "--work", paths.work, "--out", paths.lanes, "--parts", "main," + ",".join(SUBPARTS),
                       "--names", paths.lanes_names, "--jobs", str(min(jobs, 3)), "--lanes"],
        "metal": [py, "-I", os.path.join(MSL_TOOLS, "batch.py"), "--spirv-dir", paths.base, "--build", paths.metal_work,
                  "--jobs", str(jobs), "--extra-dirs", ",".join(parts), "--runtime-logs", "", "--text", "--fast-resume",
                  "--lanes-dir", paths.lanes],
    }


def tool_env(mc):
    env = dict(os.environ)
    if mc:
        env["LLVM_MC"] = mc[0]
    extra = [d for d in tool_dirs() if d not in env.get("PATH", "").split(os.pathsep)]
    env["PATH"] = os.pathsep.join(extra + [env.get("PATH", "")]) if extra else env.get("PATH", "")
    env["PYTHONIOENCODING"] = "utf-8"
    for t in ("spirv-cross", "spirv-as", "spirv-dis", "spirv-val"):
        env["SHADERC_" + t.upper().replace("-", "_")] = find_tool([t], "SHADERC_SPIRV_CROSS" if t == "spirv-cross" else None) or t
    return env


def run_logged(cmd, env, log_path):
    """Run `cmd`, show its output as it comes and append it to the log. Returns the exit code."""
    with open(log_path, "a") as log:
        log.write("\n$ " + " ".join(cmd) + "\n")
        log.flush()
        with subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace") as p:
            for line in p.stdout:
                sys.stdout.write(line)
                sys.stdout.flush()
                log.write(line)
        return p.returncode


def tree_bytes(folder):
    total, seen = 0, set()
    for root, _dirs, files in os.walk(folder):
        for f in files:
            try:
                st = os.stat(os.path.join(root, f))
            except OSError:
                continue
            if (st.st_dev, st.st_ino) in seen:
                continue
            seen.add((st.st_dev, st.st_ino))
            total += st.st_size
    return total


def copy_history_tools(paths):
    """The profile generator reads ../runtime/src/bcpack_stream.h beside its tools folder; the repository keeps it in portable/."""
    shutil.rmtree(paths.history_tree, ignore_errors=True)
    runtime = os.path.join(paths.history_tree, "runtime", "src")
    os.makedirs(runtime)
    shutil.copytree(TRANSLATOR_TOOLS, os.path.join(paths.history_tree, "tools"))
    for h in ("bcpack.h", "bcpack_stream.h"):
        shutil.copy(os.path.join(PORT, "portable", "src", h), runtime)


def store_files(manifest):
    """The files the rows of a shader store's manifest.tsv name (its own library, a split variant's mesh and object stage)."""
    files, rows = set(), 0
    with open(manifest, encoding="utf-8") as f:
        for line in f:
            if line.startswith("#") or not line.strip():
                continue
            col = line.rstrip("\n").split("\t")
            rows += 1
            files.update(col[i] for i in (4, 11, 12) if len(col) > i and col[i] not in ("", "-"))
    return sorted(files), rows


def install_store(paths):
    """OUT/apple/metal from the build folder: the manifest, the list of shaders without a row, and the texts they name."""
    run = os.path.join(paths.metal_work, "runs", "main")
    files, rows = store_files(os.path.join(run, "manifest.tsv"))
    part = paths.metal + ".part"
    shutil.rmtree(part, ignore_errors=True)
    for f in files:
        dst = os.path.join(part, *f.split("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        os.link(os.path.join(paths.metal_work, *f.split("/")), dst)
    os.makedirs(os.path.join(part, "runs", "main"))
    for name in ("manifest.tsv", "unsupported.tsv"):
        shutil.copy(os.path.join(run, name), os.path.join(part, "runs", "main", name))
    shutil.rmtree(paths.metal, ignore_errors=True)
    os.replace(part, paths.metal)
    return rows, len(files)


def verify_metal(paths):
    """Check OUT/apple/metal. Returns (problems, counts)."""
    problems, counts = [], {}
    run = os.path.join(paths.metal, "runs", "main")
    try:
        files, counts["metal rows"] = store_files(os.path.join(run, "manifest.tsv"))
        with open(os.path.join(run, "unsupported.tsv"), encoding="utf-8") as f:
            counts["metal: no row"] = sum(1 for line in f if line.strip() and not line.startswith("#"))
    except OSError as e:
        return ["the Metal shader folder is unreadable (%s)" % e], counts
    counts["metal texts"], bad = len(files), 0
    for f in files:
        try:
            with open(os.path.join(paths.metal, *f.split("/")), "rb") as g:
                head = g.read(9)
        except OSError:
            head = b""
        bad += len(head) < 9 or head[:4] != b"MSLZ"
    if bad or not files:
        problems.append("%d of %d Metal texts are missing or damaged" % (bad, len(files)))
    return problems, counts


def verify(paths, sample, steps=()):
    """Check the assembled folder, with what the chosen `steps` add to it. Returns (problems, counts). Reads every index and the
    first word of every module."""
    problems, counts = [], {}
    for part in ("",) + SUBPARTS:
        folder = os.path.join(paths.spirv, part) if part else paths.spirv
        try:
            index = load_json(os.path.join(folder, "index.json"))
        except (OSError, ValueError) as e:
            problems.append("%s: index.json unreadable (%s)" % (part or "main", e))
            continue
        counts[part or "main"] = len(index)
        bad = 0
        for name in index:
            p = os.path.join(folder, name + ".spv")
            try:
                with open(p, "rb") as f:
                    head = f.read(4)
            except OSError:
                bad += 1
                continue
            if head != b"\x03\x02\x23\x07":
                bad += 1
        if bad:
            problems.append("%s: %d of %d modules are missing or are not SPIR-V" % (part or "main", bad, len(index)))
    for extra in ("native_hashes.txt", "wave64_emulate.txt"):
        if not os.path.isfile(os.path.join(paths.spirv, extra)):
            problems.append("%s is not in %s (the runtime reads it)" % (extra, paths.spirv))
    try:
        dxbc = sum(1 for f in os.listdir(paths.dxbc) if f.endswith(".dxbc"))
    except OSError:
        dxbc = 0
    counts["dxbc containers"] = dxbc
    if dxbc == 0:
        problems.append("%s holds no .dxbc container: native_hashes.txt names ../dxbc/*.dxbc" % paths.dxbc)
    history = os.path.getsize(paths.history) if os.path.isfile(paths.history) else None
    if history != HISTORY_BYTES and (history is not None or "textures" in steps):
        problems.append("%s is missing or damaged: the game's BC7 and BC6H textures need it (step textures)" % paths.history)
    if os.path.isdir(paths.metal) or "metal" in steps:
        more, metal = verify_metal(paths)
        problems += more
        counts.update(metal)
    val = find_tool(["spirv-val"])
    if sample and val:
        mods = []
        for part in ("",) + SUBPARTS:
            folder = os.path.join(paths.spirv, part) if part else paths.spirv
            mods += [os.path.join(folder, f) for f in os.listdir(folder) if f.endswith(".spv")] if os.path.isdir(folder) else []
        random.Random(1).shuffle(mods)
        failed = 0
        for m in mods[:sample]:
            r = subprocess.run([val] + SPIRV_VAL_ARGS + [m], capture_output=True, text=True)
            if r.returncode != 0:
                failed += 1
                if failed <= 3:
                    problems.append("spirv-val rejects %s: %s" % (m, (r.stderr or r.stdout).strip().splitlines()[:1]))
        counts["spirv-val sample"] = min(sample, len(mods))
        if failed:
            problems.append("spirv-val rejected %d of %d sampled modules" % (failed, min(sample, len(mods))))
    return problems, counts


# ---------------------------------------------------------------- main

PLAN_TEXT = """\
Plan:
  1. translate    make_game.py --stages check,shaders      about 3 h and 22 GiB on the M4 Pro the repository's authors used
                  (README: "shader extraction and translation (about 3 h, 22 GiB)"); slower machines take longer
  2. names        the vertex shaders of the base corpus (main part and exe, fspx, bvh, library) -> vs_names.txt
  3. retranslate  build_corpus.py --names vs_names.txt     only those, with --apple-float-controls --vs-lane-from-ballot
  4. assemble     assemble_corpus.py                       OUT/apple/spirv and OUT/apple/dxbc
  5. textures     build_dstorage_history.py                OUT/apple/bcpack/history.bcph (about 2 min on that M4 Pro)
  6. metal        pipelines.py, mesh_fit.py, build_corpus.py --lanes (the mesh shaders in their faster form), batch.py --text
                  OUT/apple/metal (about 29,000 shaders, not timed yet)
  7. verify       every index, the SPIR-V magic of every module, spirv-val on a sample, every Metal text
The game folder is only read. Needs about %d GiB free (make_game's minimum; %d is comfortable)."""


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--package", help="the folder that directly holds shaders.rpf")
    ap.add_argument("--exe", help="the game's executable (any name)")
    ap.add_argument("--out", help="a new or empty folder; the result is OUT/apple")
    ap.add_argument("--work", help="reuse a make_game work folder (every step but translate)")
    ap.add_argument("--jobs", type=int, default=3, help="translation jobs (the re-translation uses at most 3)")
    ap.add_argument("--only", help="comma list of steps: " + ",".join(STEPS))
    ap.add_argument("--redo", action="store_true", help="run the chosen steps again even if finished (deletes OUT/apple first)")
    ap.add_argument("--clean", action="store_true", help="after success delete what this script made besides OUT/apple")
    ap.add_argument("--verify-sample", type=int, default=300, help="modules checked with spirv-val (0 = none)")
    ap.add_argument("--check", action="store_true", help="only check this computer and the paths, then stop")
    ap.add_argument("--dry-run", action="store_true", help="print the plan and the commands, run nothing")
    a = ap.parse_args(argv)
    if a.jobs < 1:
        ap.error("--jobs must be at least 1")
    only = [s for s in (a.only.split(",") if a.only else STEPS)]
    for s in only:
        if s not in STEPS:
            ap.error("unknown step %r (steps: %s)" % (s, ", ".join(STEPS)))
    if a.package:
        a.package = os.path.abspath(a.package)
    if a.exe:
        a.exe = os.path.abspath(a.exe)

    if a.check and not a.out:
        print("Checking this computer:")
        problems = preflight(a)
        print("\n%s" % ("Everything the shader build needs is here." if not problems else
                        "%d thing(s) missing; fix them and run again." % len(problems)))
        return 2 if problems else 0

    if not a.out:
        ap.error("--out DIR is required (except with --check alone)")
    if not a.work and not a.package and "translate" in only:
        ap.error("--package DIR (and --exe FILE) are needed to translate; or --work DIR to reuse a make_game work folder")
    paths = Paths(a.out, a.work)
    package = a.package or (paths.game if os.path.isfile(os.path.join(paths.game, "shaders.rpf")) else None)
    if not package and ("textures" in only or "metal" in only and not os.path.isfile(paths.pairs)):
        ap.error("--package DIR is needed for the steps textures and metal")
    if a.package and inside(paths.out, a.package):
        ap.error("--out must not be inside the game package folder (the game folder is only read)")
    if os.path.isdir(paths.out) and os.listdir(paths.out) and not os.path.isfile(os.path.join(paths.out, MARKER)):
        ap.error("%s is not empty and was not made by this script; use a new folder" % paths.out)

    print("Checking this computer:")
    problems = preflight(a, only)
    py = (find_python() or "python3") if "translate" in only else sys.executable
    mc = find_llvm_mc()
    jobs = a.jobs
    cmds = commands(paths, py, jobs, package)
    if a.dry_run or a.check:
        print()
        print(PLAN_TEXT % (MIN_FREE_GIB, COMFORT_FREE_GIB))
        print("\nCommands:")
        for k, c in cmds.items():
            print("  %-12s %s" % (k, " ".join(shlex.quote(x) for x in c)))
        if not a.work:
            print("  (the game folder is mirrored with links into %s first, and %s is linked in as %s)" % (paths.game, a.exe or "the exe", EXE_NAME))
        print("\n%s" % ("Dry run: nothing was run." if a.dry_run else ""))
        if problems:
            print("%d thing(s) would stop a real run (above)." % len(problems))
        return 2 if problems else 0
    if problems:
        print("\nNot starting: %d thing(s) missing (above)." % len(problems), file=sys.stderr)
        return 2

    os.makedirs(paths.out, exist_ok=True)
    os.makedirs(paths.state, exist_ok=True)
    with open(os.path.join(paths.out, MARKER), "w") as f:
        f.write("made by tools/ios/build_shader_corpus.py\n")
    env = tool_env(mc)
    t_all = time.time()

    def done(step):
        return os.path.isfile(os.path.join(paths.state, step + ".done")) and not a.redo

    def finish(step):
        with open(os.path.join(paths.state, step + ".done"), "w") as f:
            f.write(time.strftime("%Y-%m-%d %H:%M:%S\n"))

    def step_run(step):
        t0 = time.time()
        print("\n== %s ==" % step, flush=True)
        rc = run_logged(cmds[step], env, paths.log)
        if rc != 0:
            raise Problem("%s failed (exit %d); the log is %s and the step can be run again" % (step, rc, paths.log))
        print("== %s done in %.0f s ==" % (step, time.time() - t0), flush=True)

    try:
        if "translate" in only:
            if os.path.isfile(os.path.join(paths.base, "index.json")) and (a.work or done("translate")):
                print("\n== translate: the base corpus is already at %s ==" % paths.base)
            else:
                if a.work:
                    print("\n== translate: --work has no corpus yet; make_game will fill it ==")
                if not a.package:
                    raise Problem("there is no base corpus in %s and no --package to make one" % paths.work)
                n = link_tree(a.package, a.exe, paths.game)
                print("\nmirrored the game folder with links: %d folders, %d symbolic and %d hard links" %
                      (n["dirs"], n["links"], n["hard"]))
                os.makedirs(paths.work, exist_ok=True)
                step_run("translate")
                finish("translate")
        if "names" in only:
            names = vs_names(paths.base)
            if not names:
                raise Problem("the base corpus at %s has no vertex shader: nothing to re-translate" % paths.base)
            write_lines(paths.names, names)
            print("\n== names: %d vertex shaders (%d in sub-parts) -> %s ==" %
                  (len(names), sum(1 for n in names if "/" in n), paths.names))
        if "retranslate" in only:
            if not os.path.isfile(paths.names):
                raise Problem("%s is missing: run the names step first" % paths.names)
            step_run("retranslate")
        if "assemble" in only:
            complete = os.path.isfile(os.path.join(paths.spirv, "shaders_vk.json"))   # written last by assemble_corpus.py
            if complete and not a.redo:
                print("\n== assemble: %s already holds a finished corpus (use --redo to rebuild it) ==" % paths.spirv)
            else:
                if os.path.isdir(paths.apple):
                    print("\n(removing the unfinished or old %s)" % paths.apple)
                    shutil.rmtree(paths.apple)
                step_run("assemble")
        if "textures" in only:
            copy_history_tools(paths)
            step_run("textures")
            shutil.rmtree(paths.history_tree, ignore_errors=True)
        if "metal" in only:
            if a.redo:
                shutil.rmtree(paths.metal_work, ignore_errors=True)
                shutil.rmtree(paths.lanes, ignore_errors=True)
            if not os.path.isfile(paths.pairs):
                step_run("pairs")
            step_run("mesh sizes")
            names = wave64_mesh_names(paths.base)
            if names:
                write_lines(paths.lanes_names, names)
                step_run("mesh lanes")
            cmds["metal"] = commands(paths, py, jobs, package)["metal"]    # the sub-parts exist only after translate
            step_run("metal")
            print("\n== metal: %d shaders in %d texts -> %s ==" % (*install_store(paths), paths.metal))
        if "verify" in only:
            print("\n== verify ==", flush=True)
            vp, counts = verify(paths, a.verify_sample, only)
            for k, v in counts.items():
                print("  %-18s %d" % (k, v))
            if vp:
                for p in vp:
                    print("  PROBLEM  " + p, file=sys.stderr)
                raise Problem("verify found %d problem(s)" % len(vp))
            print("  the folder is complete as far as these checks go")
            print("  size on disk: %.1f GiB (hard-linked files counted once)" % (tree_bytes(paths.apple) / 2 ** 30))
    except Problem as e:
        print("\nstopped: %s" % e, file=sys.stderr)
        return 1

    if a.clean and paths.own_work and "assemble" in only and os.path.isfile(os.path.join(paths.spirv, "index.json")):
        for d in (paths.work, paths.game, paths.make_out, paths.retrans, paths.metal_work, paths.lanes):
            if os.path.isdir(d) and inside(d, paths.out) and os.path.abspath(d) != paths.out:
                shutil.rmtree(d, ignore_errors=True)
        print("\ncleaned: the work folders are removed; %s keeps its own (hard-linked) files" % paths.apple)
    print("\nDone in %.0f min. Copy this folder, with everything inside it, into the game folder you import on the iPhone:" %
          ((time.time() - t_all) / 60))
    print("  " + paths.apple)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Problem as e:
        print("error: %s" % e, file=sys.stderr)
        sys.exit(1)
    except KeyboardInterrupt:
        print("\ninterrupted; run the same command again to resume", file=sys.stderr)
        sys.exit(130)
