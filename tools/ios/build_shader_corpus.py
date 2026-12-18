#!/usr/bin/env python3
"""Build the translated-shader folder the iPhone port needs, from your own copy of the game.

The iPhone engine draws through Vulkan on MoltenVK, so it needs the shaders in the form the repository's Vulkan path reads
(`LEONIDA_SHADERS`): a folder `apple/spirv` (one SPIR-V module per shader plus index.json, native_hashes.txt and
wave64_emulate.txt) and, next to it, `apple/dxbc` (the game's own DXBC containers, which native_hashes.txt names as
../dxbc/NAME.dxbc). The phone cannot make them (218,000 lines of Python plus llvm-mc), so a computer does, once:

  1. translate   shaders_vk/translator/make_game.py --stages check,shaders      the base corpus (about 3 h and 22 GiB on the
                                                                                 M4 Pro the repository's authors used)
  2. names       every vertex shader of the base corpus, main part and the exe/fspx/bvh/library sub-parts
  3. retranslate shaders_vk/tools/build_corpus.py --names ...                    only those, with the Apple flags
                                                                                 (--apple-float-controls --vs-lane-from-ballot)
  4. assemble    shaders_vk/tools/assemble_corpus.py                             vertex shaders from step 3; every other
                                                                                 stage is the base module with the float-controls
                                                                                 preamble stripped (what the Apple flag changes)
  5. verify      counts, SPIR-V magic of every module, spirv-val on a sample

Nothing is written to the game folder; the executable is only linked. No game data is read by anything but the repository's
own tools. This script is a wrapper: it adds no translation logic.

  build_shader_corpus.py --check                              what is missing on this computer (exit 2 when something is)
  build_shader_corpus.py --package DIR --exe FILE --out DIR --dry-run
  build_shader_corpus.py --package DIR --exe FILE --out DIR   [--jobs N] [--work DIR] [--clean]

--package is the folder that directly holds shaders.rpf; --exe is the game's executable (any name). --work reuses an existing
make_game work folder (for example `build/corpus/work` of tools/setup.sh on a Mac): steps 2-5 then run on it and make_game is
not started. When it finishes, copy OUT/apple (both folders) into the game folder you import on the phone.

Status: written on Linux and tested there on synthetic folders (tools/ios/test_build_shader_corpus.py) and on a macOS CI
runner; the translation itself has not been run on real game data by this wrapper. Windows is untested (links need Developer
Mode or an NTFS volume). Python 3.12 or newer, llvm-mc 21+ with the AMDGPU target, spirv-as and spirv-val are needed.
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
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PORT = os.path.dirname(os.path.dirname(HERE))
MAKE_GAME = os.path.join(PORT, "shaders_vk", "translator", "make_game.py")
BUILD_CORPUS = os.path.join(PORT, "shaders_vk", "tools", "build_corpus.py")
ASSEMBLE = os.path.join(PORT, "shaders_vk", "tools", "assemble_corpus.py")
EXE_NAME = "game_scarlett_master.exe"
SUBPARTS = ("exe", "fspx", "bvh", "library")
MARKER = ".gta6rt-shader-corpus"
MIN_FREE_GIB = 30           # make_game's own number for its shaders stage
COMFORT_FREE_GIB = 40
MIN_PYTHON = (3, 12)        # make_game.py's preflight
MIN_LLVM = 21               # make_game.py: "llvm-mc (LLVM 21+ with the AMDGPU target)"
STEPS = ("translate", "names", "retranslate", "assemble", "verify")
SPIRV_VAL_ARGS = ["--target-env", "vulkan1.2", "--allow-offset-texture-operand"]   # the translator's own validation call

HOMEBREW_DIRS = ["/opt/homebrew/bin", "/opt/homebrew/opt/llvm/bin", "/usr/local/bin", "/usr/local/opt/llvm/bin"]


class Problem(Exception):
    """A user-facing failure: printed without a traceback."""


# ---------------------------------------------------------------- tools

def tool_dirs():
    dirs = list(HOMEBREW_DIRS)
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
    need_spirv = need_translate or "retranslate" in steps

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
    if need_spirv:
        for t in ("spirv-as", "spirv-val"):
            p = find_tool([t])
            if p:
                ok("%s (%s)" % (t, p))
            else:
                bad(t, "macOS: brew install spirv-tools; Debian/Ubuntu: apt install spirv-tools; or the Vulkan SDK")
    for name, p in (("make_game.py", MAKE_GAME), ("build_corpus.py", BUILD_CORPUS), ("assemble_corpus.py", ASSEMBLE)):
        if (name == "make_game.py" and not need_translate) or (name == "build_corpus.py" and "retranslate" not in steps) or \
                (name == "assemble_corpus.py" and "assemble" not in steps):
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
    package = getattr(args, "package", None) if need_translate else None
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


def vs_names(spirv):
    """Every vertex shader of make_game's corpus `spirv`: bare names for the main part, "part/name" for the sub-parts.
    The order is sorted so two runs write the same list."""
    main_index = os.path.join(spirv, "index.json")
    if not os.path.isfile(main_index):
        raise Problem("%s is missing: the base corpus has not been made (step translate)" % main_index)
    names = sorted(n for n, m in load_json(main_index).items() if m.get("stage") == "vs")
    for part in SUBPARTS:
        p = os.path.join(spirv, part, "index.json")
        if os.path.isfile(p):
            names += sorted("%s/%s" % (part, n) for n, m in load_json(p).items() if m.get("stage") == "vs")
    return names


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
        self.apple = os.path.join(self.out, "apple")
        self.spirv = os.path.join(self.apple, "spirv")
        self.dxbc = os.path.join(self.apple, "dxbc")
        self.base = os.path.join(self.work, "shaders", "spirv")
        self.log = os.path.join(self.out, "shader-corpus.log")
        self.state = os.path.join(self.out, "state")


def commands(paths, py, jobs):
    """The three tool invocations, as argument lists (what --dry-run prints and what a run executes)."""
    return {
        "translate": [py, "-I", MAKE_GAME, "--game", paths.game, "--out", paths.make_out, "--work", paths.work,
                      "--stages", "check,shaders", "--jobs", str(jobs), "--no-tui"],
        "retranslate": [py, "-I", BUILD_CORPUS, "--work", paths.work, "--out", paths.retrans, "--parts",
                        "main," + ",".join(SUBPARTS), "--names", paths.names, "--jobs", str(min(jobs, 3))],
        "assemble": [py, "-I", ASSEMBLE, "--base", paths.base, "--out", paths.spirv, "--retranslated", paths.retrans],
    }


def tool_env(mc):
    env = dict(os.environ)
    if mc:
        env["LLVM_MC"] = mc[0]
    extra = [d for d in tool_dirs() if d not in env.get("PATH", "").split(os.pathsep)]
    env["PATH"] = os.pathsep.join(extra + [env.get("PATH", "")]) if extra else env.get("PATH", "")
    env["PYTHONIOENCODING"] = "utf-8"
    return env


def run_logged(cmd, env, log_path):
    """Run `cmd`, show its output as it comes and append it to the log. Returns the exit code."""
    with open(log_path, "a") as log:
        log.write("\n$ " + " ".join(cmd) + "\n")
        log.flush()
        p = subprocess.Popen(cmd, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace")
        for line in p.stdout:
            sys.stdout.write(line)
            sys.stdout.flush()
            log.write(line)
        return p.wait()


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


def verify(paths, sample, say=print):
    """Check the assembled folder. Returns (problems, counts). Reads every index and the first word of every module."""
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
  5. verify       every index, the SPIR-V magic of every module, spirv-val on a sample
The game folder is only read. Needs about %d GiB free (make_game's minimum; %d is comfortable)."""


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--package", help="the folder that directly holds shaders.rpf")
    ap.add_argument("--exe", help="the game's executable (any name)")
    ap.add_argument("--out", help="a new or empty folder; the result is OUT/apple")
    ap.add_argument("--work", help="reuse a make_game work folder (steps 2-5 only)")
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
    if a.package and inside(paths.out, a.package):
        ap.error("--out must not be inside the game package folder (the game folder is only read)")
    if os.path.isdir(paths.out) and os.listdir(paths.out) and not os.path.isfile(os.path.join(paths.out, MARKER)):
        ap.error("%s is not empty and was not made by this script; use a new folder" % paths.out)

    print("Checking this computer:")
    problems = preflight(a, only)
    py = (find_python() or "python3") if "translate" in only else sys.executable
    mc = find_llvm_mc()
    jobs = a.jobs
    cmds = commands(paths, py, jobs)
    if a.dry_run or a.check:
        print()
        print(PLAN_TEXT % (MIN_FREE_GIB, COMFORT_FREE_GIB))
        print("\nCommands:")
        for k in ("translate", "retranslate", "assemble"):
            print("  %-12s %s" % (k, " ".join(shlex.quote(c) for c in cmds[k])))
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
        if "verify" in only:
            print("\n== verify ==", flush=True)
            vp, counts = verify(paths, a.verify_sample)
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
        for d in (paths.work, paths.game, paths.make_out, paths.retrans):
            if os.path.isdir(d) and inside(d, paths.out) and os.path.abspath(d) != paths.out:
                shutil.rmtree(d, ignore_errors=True)
        print("\ncleaned: the work folders are removed; %s keeps its own (hard-linked) files" % paths.apple)
    print("\nDone in %.0f min. Copy this folder into the game folder you import on the iPhone (both folders inside it):" %
          ((time.time() - t_all) / 60))
    print("  " + paths.apple)
    print("  apple/spirv   (index.json, native_hashes.txt, wave64_emulate.txt, the modules)")
    print("  apple/dxbc    (the game's DXBC containers; native_hashes.txt names ../dxbc/...)")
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
