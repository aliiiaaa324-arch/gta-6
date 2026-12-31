"""Makes the game's shaders ready for the Metal renderer on the phone itself, from the user's own game folder: no computer, no program
started. It runs in the app's embedded Python, with the translator (shaders_vk/translator/tools) and the Metal recipe
(shaderc_msl/tools) a computer uses for the same work (tools/ios/build_shader_corpus.py), so the results are the same.

  prepare(package, exe, store)  lists every shader without translating any. Minutes at most; afterwards the game can start.
  Maker(store).make(name)       translates one shader: when the game asks for it, or ahead of time in the order of order.txt.

STORE/apple has the shape of the computer-made folder shaders/apple, and the engine reads it the same way. What differs:
  spirv/index.json       an entry has only what is known without translating: the stage, the program's SHA-256, a vertex shader's
                         inputs, and "made": false.
  spirv/made.jsonl       {"name", "entry"} a line: the whole entry of a shader that make() finished.
  spirv/code/SHA-256     the program of a finished shader that reads constants beside its code.
  metal/runs/main/*.tsv  get a row when make() finishes a shader.
STORE/maker is the maker's own: state.json (what the list and the shaders were made from), order.txt, mesh_pairs.json (which pixel
shaders each mesh shader is drawn with), ps_reads.jsonl (what those read) and parts/ (the shaders that are not in shaders.rpf's list:
the pipeline library's compute programs and those in the game's executable and DLLs).

  python3 maker.py PACKAGE STORE [--exe FILE] [--make all|NAME...]     the same on a computer, for tests
"""
import argparse
import contextlib
import hashlib
import io
import json
import mmap
import os
import re
import shutil
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
# In the app every tool lies beside this file; in the repository they are where a computer uses them.
FOLDERS = [d for d in (os.path.join(REPO, *p) for p in (("shaderc_msl", "tools"), ("d3d12_metal", "tools"), ("shaders_vk", "translator", "tools"),
                                                      ("shaders_vk", "translator-fork", "tools"))) if os.path.isdir(d)] or [HERE]
sys.path[:0] = [d for d in FOLDERS + [HERE] if d not in sys.path]
import batch  # noqa: E402
import fspx_unpack  # noqa: E402
import fssm_unpack  # noqa: E402
import lanes_cs  # noqa: E402
import lanes_in_thread  # noqa: E402
import mesh_fit  # noqa: E402
import mesh_split  # noqa: E402
import native_pso_hashes  # noqa: E402
import pe_shader_containers  # noqa: E402
import pipelines  # noqa: E402
import rdna2spirv  # noqa: E402
import scripts  # noqa: E402
import shader_carve  # noqa: E402
import shader_disasm  # noqa: E402
import shader_library  # noqa: E402
import shader_meta  # noqa: E402
import shaderc_msl  # noqa: E402
import spirv_asm  # noqa: E402
import spirv_dis  # noqa: E402

try:
    import _via_spirv_cross  # the app's own SPIRV-Cross and SPIRV-Tools
    import _via_spirv_tools
except ImportError:
    _via_spirv_cross = None

STAGES = ("vs", "ps", "ms", "cs", "gs")
FSPX_DLL, BVH_DLL = "amd_fidelityfx_upscaler_xbox.dll", "XboxBvhBuilder.dll"
CPU = {"fspx": "gfx1030"}                    # of a part's listings, else gfx1013 (shaders_vk/translator/make_game.py)
SHARED_BYTES = {"bvh": 32768}                # cap on a compute shader's group memory, else the translator's own
UNTRANSLATED = (rdna2spirv.Unsupported, IndexError, KeyError, ValueError, AssertionError, TypeError, AttributeError,
                ZeroDivisionError, RecursionError)
# The faster form of a shader for waves of 64 lanes: each thread has two of them, and a SIMD group is a wave (translator-fork/tools).
TWO_LANES = {"ms": lanes_in_thread, "cs": lanes_cs}
MANIFEST_HEAD = "# shaderc_msl manifest v3 hash=fnv1a_fmix32 root=../..\n" + batch.MANIFEST_COLUMNS
UNSUPPORTED_HEAD = "# shaders with no manifest row: name, stage, status, reason, where the scripts gave up\n"
# Raised when what an older app made is wrong or slow. An app with other scripts and the same number keeps it and only tries the refused
# shaders again, because making all of them takes a phone very long. tests/results.txt tells when the results change.
EDITION = 5


# What textures.py makes the texture profile with. No shader depends on them.
TEXTURE_SCRIPTS = {"bcpack.py", "bcpack_history_calib.py", "bcpack_tables.py", "bcpack_tables_bptc.py", "build_dstorage_history.py",
                   "calibrated_texture.py", "gen_bcpack_runtime_tables.py", "tex_headers.py", "textures.py", "ttpf_mips.py"}


class Stopped(Exception):
    """The caller of prepare() asked it to stop."""


class Unfit(Exception):
    """A file of the game cannot be used as it is. The message begins with its name and is for the person (ios/App/SetupChecks.cpp)."""
    plain = True


def in_process():
    """Uses the SPIRV-Cross and SPIRV-Tools in the app, and this repository's own SPIR-V assembler and disassembler, in place of the programs."""
    def run(command, _timeout):
        start = time.monotonic()
        code, out, err = _via_spirv_cross.run([str(a) for a in command[1:]])
        return code, out, err, time.monotonic() - start

    def rewrite_file(spv, rewrite=lanes_in_thread.transform):
        with open(spv, "rb") as f:
            words = memoryview(_via_spirv_tools.ssa(f.read())).cast("I")
        text = rewrite(spirv_dis.disassemble(words))
        data = spirv_asm.assemble(text, target_env="vulkan1.2")
        _via_spirv_tools.validate(data)
        with open(spv, "wb") as f:
            f.write(data)

    shaderc_msl.run = run
    shaderc_msl._TOOLS["text_versions"] = {"spirv_cross": _via_spirv_cross.revision}
    lanes_in_thread.rewrite_file = rewrite_file


mesh_split.SPIRV_AS = mesh_split.SPIRV_DIS = "python"
if _via_spirv_cross:
    in_process()
rdna2spirv.WAVE64_EMULATE = rdna2spirv.F16_HALVES = lanes_in_thread.KEEP_THREADS = True    # shaders_vk/tools/build_corpus.py


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def tools_digest(textures=False):
    """Of every script that a shader can depend on, or of those that the texture profile does."""
    h = hashlib.sha256()
    for folder in FOLDERS + ([HERE] if HERE not in FOLDERS else []):
        for name in sorted(n for n in os.listdir(folder) if n.endswith(".py") and (n in TEXTURE_SCRIPTS) == textures):
            with open(os.path.join(folder, name), "rb") as f:
                h.update(name.encode() + b"\0" + hashlib.sha256(f.read()).digest())
    return h.hexdigest()


def made_with(textures=False):
    """The same, and the changed scripts that run in the place of some (scripts.py). What was made before such a change stays."""
    return tools_digest(textures) + scripts.digest(lambda file: (file in TEXTURE_SCRIPTS) == textures)


def write(path, text):
    """Writes a whole file or leaves the old one. One that has this text already is not written."""
    with contextlib.suppress(OSError), open(path, "rb") as f:
        if f.read() == text.encode():
            return
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".part", "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(path + ".part", path)


def append(path, line):
    """One write, so that lines of several threads and a stop in between leave whole lines."""
    fd = os.open(path, os.O_WRONLY | os.O_APPEND | os.O_CREAT, 0o644)
    try:
        os.write(fd, line.encode())
    finally:
        os.close(fd)


def lines(path):
    """The whole lines of a file; a last one without its end is what a stop left."""
    try:
        with open(path, encoding="utf-8") as f:
            return [line for line in f if line.endswith("\n")]
    except OSError:
        return []


def read_json(path, default):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return default


class Store:
    def __init__(self, folder):
        self.folder = os.path.abspath(folder)
        join = lambda *p: os.path.join(self.folder, *p)
        self.dxbc, self.spirv, self.metal, self.own = join("apple", "dxbc"), join("apple", "spirv"), join("apple", "metal"), join("maker")
        self.index, self.made = os.path.join(self.spirv, "index.json"), os.path.join(self.spirv, "made.jsonl")
        self.manifest = os.path.join(self.metal, "runs", "main", "manifest.tsv")
        self.unsupported = os.path.join(self.metal, "runs", "main", "unsupported.tsv")
        self.parts, self.state = os.path.join(self.own, "parts"), os.path.join(self.own, "state.json")
        self.order, self.pairs = os.path.join(self.own, "order.txt"), os.path.join(self.own, "mesh_pairs.json")
        self.reads = os.path.join(self.own, "ps_reads.jsonl")

    def container(self, name):
        part, _, stem = name.rpartition("/")
        return os.path.join(self.parts, part, stem + ".dxbc") if part else os.path.join(self.dxbc, stem + ".dxbc")

    def entries(self):
        """The list of prepare(): name -> entry, the parts' names with the part before a slash."""
        index = read_json(self.index, {})
        for part in sorted(os.listdir(self.spirv)) if os.path.isdir(self.spirv) else []:
            for stem, entry in read_json(os.path.join(self.spirv, part, "index.json"), {}).items():
                index[part + "/" + stem] = entry
        return index


# ---- the list

def game_files(package, exe):
    """The game's files with shaders in them: (path, part)."""
    found = [(os.path.join(package, "shaders.rpf"), "")]
    beside = [package] + ([os.path.dirname(os.path.abspath(exe))] if exe else [])
    for name, part in ((FSPX_DLL, "fspx"), (BVH_DLL, "bvh")):
        found += [(p, part) for p in [os.path.join(d, name) for d in beside] if os.path.isfile(p)][:1]
    return found + ([(exe, "exe")] if exe and os.path.isfile(exe) else [])


def no_shader(archive, name):
    """What a file without any shader looks like."""
    size, places = len(archive), 100
    starts = [size * i // places for i in range(places)]
    empty = sum(not archive[at:at + 4096].strip(b"\0") for at in starts)
    why = ", and about %d%% of it is empty: its download or copy did not finish." % empty if empty > 1 else ": it is damaged, or it is another file."
    return "%s (%.1f MB) has no shader in it%s" % (name, size / 1e6, why)


def stamps(files):
    return [[os.path.basename(p), part, os.stat(p).st_size, int(os.stat(p).st_mtime)] for p, part in files]


def entry_of(stage, data, program):
    """What the list says about a shader with an FSSM program."""
    entry = {"stage": stage, "fssm_sha256": sha256(program), "made": False}
    if stage == "vs":
        entry["input_signature"] = shader_meta.read_dxbc_meta(data).get("input_signature", [])
    return entry


def list_archive(archive, store, tell):
    """The shaders.rpf part of the list. Returns (entries, name by the HASH digest of its container, the other names of a digest)."""
    entries, by_digest, native = {}, {}, {}
    os.makedirs(store.dxbc, exist_ok=True)
    for old in os.scandir(store.dxbc):
        os.unlink(old.path)
    blocks = shader_library.library_blocks(archive)
    try:
        start, first = next(blocks)
    except (shader_library.LibraryError, StopIteration):
        start, first = len(archive), None

    def search(pos):
        return shader_carve.ENTRY.search(archive, pos, start)

    for row, data in shader_carve.carve(archive, search, []):
        tell("list", row["offset"], start)
        stem, stage = row["file"][:-5], row["stage"]
        with open(os.path.join(store.dxbc, row["file"]), "wb") as f:
            f.write(data)
        digest = native_pso_hashes.hash_digest(data)
        if digest:
            by_digest.setdefault(digest.hex(), []).append(stem)
        try:
            program = fssm_unpack.unpack(data)[0] if stage in STAGES else None
        except Exception:  # noqa: BLE001 - whatever is wrong with one container, the others stay (fssm_unpack.py does the same)
            program = None
        if program:
            entries[stem] = entry_of(stage, data, program)
    names = {d: sorted(stems) for d, stems in by_digest.items()}
    for digest, stems in names.items():
        for stem in stems:
            if stem in entries:
                try:
                    native_pso_hashes.add(native, stem, bytes.fromhex(digest), entries[stem], "../dxbc/" + stem + ".dxbc")
                except ValueError as e:     # one digest for two programs: a pipeline that names it cannot be told which
                    print("maker:", e)
                    native.pop(digest, None)
                    break
    os.makedirs(store.spirv, exist_ok=True)
    native_pso_hashes.write(store.spirv, {k: v[:2] for k, v in native.items()})
    if first is not None:
        tell("library", 0, 1)
        with open(os.path.join(store.own, "library.bin"), "wb") as f:
            f.write(first)
            for _, data in blocks:
                f.write(data)
    return entries, names, first is not None


def list_library(store, names):
    """The pipeline library: its compute programs become the part "library". Returns (their entries, the pipelines by shader names)."""
    path, folder, entries = os.path.join(store.own, "library.bin"), os.path.join(store.parts, "library"), {}
    with open(path, "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as b:
        lib = shader_library.parse(b)
        pairs = pipelines.parse(b, {d: stems[0] for d, stems in names.items()})
        pairs["digest_aliases"] = {stems[0]: stems[1:] for stems in names.values() if len(stems) > 1}
        os.makedirs(os.path.join(folder, "fspx"), exist_ok=True)
        stems = {i: shader_library.program_name(i, lib["stage"].get(i)) for i in range(lib["header"]["programs"])}
        for i, states in shader_library.compute_variants(b, lib, stems)[0].items():
            for state, stem in states.items():
                code, meta = shader_library.program_meta(b, lib, i, state)
                sources = sorted(s for d in meta["digest"] for s in names.get(d, ()))
                if sources:
                    shutil.copyfile(os.path.join(store.dxbc, sources[0] + ".dxbc"), os.path.join(folder, stem + ".dxbc"))
                for kind, data in ((".code", code), (".state", state or b""), (".json", json.dumps(meta).encode())):
                    with open(os.path.join(folder, "fspx", stem + kind), "wb") as out:
                        out.write(data)
                entries[stem] = {"stage": "cs", "fspx_code_sha256": sha256(code), "made": False}
                if state:
                    entries[stem]["fspx_state_sha256"] = sha256(state)
    os.unlink(path)
    return entries, pairs


def list_part(store, part, path):
    """The part of the shaders inside an executable or a DLL."""
    folder, entries = os.path.join(store.parts, part), {}
    with contextlib.redirect_stdout(io.StringIO()) as said, contextlib.redirect_stderr(said):
        if part == "fspx":
            fspx_unpack.main([path, "--out", folder])
        else:
            pe_shader_containers.main([path, "--extract", folder])
    for row in read_json(os.path.join(folder, "index.json"), []):
        stem = row["file"][:-5]
        try:
            if part == "fspx":
                key = {}
                for kind in ("code", "state"):
                    with open(os.path.join(folder, "fspx", stem + "." + kind), "rb") as f:
                        key["fspx_" + kind + "_sha256"] = sha256(f.read())
                entries[stem] = {"stage": row["stage"], **key, "made": False}
            else:
                with open(os.path.join(folder, row["file"]), "rb") as f:
                    data = f.read()
                program = fssm_unpack.unpack(data)[0]
                if program and row["stage"] in STAGES:
                    entries[stem] = entry_of(row["stage"], data, program)
        except (OSError, ValueError) as e:
            print("maker: %s/%s: %s" % (part, stem, e))
    return entries


def mesh_pairs(pairs):
    drawn_with, _ = mesh_fit.pairing(pairs)
    return {ms: sorted(p for p in ps if p) for ms, ps in drawn_with.items()}


def keep_made(store, index, new, again, drawn_before, drawn):
    """The shaders made before stay when the list still has the same program under the same name, and a mesh shader when that is so for the
    pixel shaders it is `drawn` with. Whole lines only. A `new` list and a changed script (`again`) give the refused ones another try.
    Returns those that get it, and the mesh shaders that were made without knowing them."""
    keys = ("fssm_sha256", "fspx_code_sha256", "fspx_state_sha256")
    program = lambda e: [e.get(k) for k in keys]
    made = {}
    for line in lines(store.made):
        row = json.loads(line)
        if row["name"] in index and program(row["entry"]) == program(index[row["name"]]):
            made[row["name"]] = line
    rows = {line.split("\t")[0]: line for line in lines(store.manifest) if not line.startswith("#")}
    rows = {n: line for n, line in rows.items() if n in made and os.path.isfile(os.path.join(store.metal, line.split("\t")[4]))}
    refused = {line.split("\t")[0]: line for line in lines(store.unsupported) if not line.startswith("#")}
    refused = {n: line for n, line in refused.items() if n in index and n not in rows and index[n]["stage"] != "gs"}
    reads = {row["name"]: (row, line) for line in lines(store.reads) for row in [json.loads(line)]}
    first = []
    if new or again:
        unknown = {n for n, (row, _) in reads.items() if n not in rows and (new or n in refused or "refused" in row)}
        blind = [ms for ms, pixels in drawn.items()
                 if ms in rows and (drawn_before.get(ms, pixels) != pixels or not unknown.isdisjoint(pixels))]
        first, refused = list(refused) + blind, {}
        for name in blind:
            del rows[name]
        for name in unknown:
            del reads[name]
    for name in sorted(n for n, e in index.items() if e["stage"] == "gs"):
        refused[name] = "\t".join([name, "gs", "cross_fail", batch.NO_GEOMETRY_STAGE]) + "\n"
    write(store.made, "".join(made[n] for n in made if n in rows))
    write(store.manifest, MANIFEST_HEAD + "".join(rows.values()))
    write(store.unsupported, UNSUPPORTED_HEAD + "".join(refused.values()))
    write(store.reads, "".join(line for _, line in reads.values()))
    return first


def teller(progress, stop):
    """tell(step, done, total) for a long work: asks stop() each time, raises Stopped when it says so, and passes ten calls a second on."""
    last = [0.0]

    def tell(step, done, total):
        if stop and stop():
            raise Stopped()
        now = time.monotonic()
        if progress and (now - last[0] > 0.1 or done in (0, total)):
            last[0] = now
            progress(step, done, total)
    return tell


def prepare(package, exe, folder, progress=None, stop=None, again=False):
    """Lists the shaders of the game in `package` with the program file `exe`. What was made before and still fits stays; `again`: a script
    was changed, so what could not be made gets another try. Returns {"shaders", "made", "refused", "new", "first": those to make before
    others}, not counting geometry shaders, which Metal does not have. progress(step, done, total) hears how far it is; stop() ends it
    with Stopped."""
    store, files = Store(folder), game_files(package, exe)
    shaders = os.path.basename(files[0][0])
    if not os.path.isfile(files[0][0]) or not os.path.getsize(files[0][0]):
        raise Unfit(shaders + (" is empty: its download or copy did not finish." if os.path.isfile(files[0][0]) else " is not in the game's folder."))
    os.makedirs(store.own, exist_ok=True)
    state = {"files": stamps(files), "edition": EDITION, "scripts": tools_digest()}
    before, drawn_before = read_json(store.state, {}), read_json(store.pairs, {})
    tell, drawn = teller(progress, stop), drawn_before
    new = before != state
    if new:
        if before.get("edition") != EDITION:
            for path in (store.state, store.made, store.reads):
                with contextlib.suppress(FileNotFoundError):
                    os.unlink(path)
            shutil.rmtree(store.metal, ignore_errors=True)
        write(store.state, json.dumps({"edition": EDITION}))              # of what is made; without files: no whole list
        shutil.rmtree(store.parts, ignore_errors=True)
        parts = {}
        with open(files[0][0], "rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as archive:
            entries, names, library = list_archive(archive, store, tell)
            if not entries:
                raise Unfit(no_shader(archive, shaders))
        pairs = {"graphics": [], "compute": [], "digest_aliases": {}}
        if library:
            parts["library"], pairs = list_library(store, names)
        for path, part in files[1:]:
            tell(part, 0, 1)
            parts[part] = list_part(store, part, path)
        for old in ("library", "fspx", "bvh", "exe"):
            shutil.rmtree(os.path.join(store.spirv, old), ignore_errors=True)
        for part, listed in parts.items():
            write(os.path.join(store.spirv, part, "index.json"), json.dumps(listed))
        write(os.path.join(store.spirv, "wave64_emulate.txt"), "on\n")
        write(store.index, json.dumps(entries))
        index = store.entries()
        drawn = mesh_pairs(pairs)
        write(store.order, "".join(n + "\n" for n in batch.order(index, pairs)[0] if index[n]["stage"] != "gs"))
    index = store.entries()
    first = keep_made(store, index, new, again, drawn_before, drawn)
    if new:
        write(store.pairs, json.dumps(drawn))
        write(store.state, json.dumps(state))
    count = lambda path: sum(not line.startswith("#") for line in lines(path))
    geometry = sum(entry["stage"] == "gs" for entry in index.values())
    return {"shaders": len(index) - geometry, "made": count(store.manifest), "refused": count(store.unsupported) - geometry, "new": new, "first": first}


def remaining(folder, first=()):
    """The shaders that wait to be made: `first`, then the others in the order of order.txt."""
    store, first = Store(folder), set(first)
    settled = {line.split("\t")[0] for path in (store.manifest, store.unsupported) for line in lines(path)}
    return sorted((name for name in (line.rstrip("\n") for line in lines(store.order)) if name not in settled), key=lambda name: name not in first)


def refusals(folder):
    """What cannot be made, one line for each reason: "NAME (and 3 more): why (SCRIPT.py, line N)"."""
    names = {}
    for line in lines(Store(folder).unsupported):
        name, *facts = line.rstrip("\n").split("\t")
        if facts and facts[0] != "gs":
            names.setdefault("".join(facts[2:]), []).append(name)
    return ["%s%s: %s" % (same[0], " (and %d more)" % (len(same) - 1) if same[1:] else "", why) for why, same in names.items()]


# ---- one shader

class Reads(dict):
    """What each pixel shader reads (mesh_fit.ps_reads), kept in ps_reads.jsonl: learned when it is made, or on the first question."""

    def __init__(self, maker):
        super().__init__()
        self.maker, self.at = maker, 0

    def __missing__(self, name):
        with contextlib.suppress(FileNotFoundError), open(self.maker.store.reads, "rb") as f:
            f.seek(self.at)
            new = f.read()
            new = new[:new.rfind(b"\n") + 1]
            self.at += len(new)
            for line in new.splitlines():
                row = json.loads(line)
                self[row["name"]] = {int(k): v for k, v in row["reads"].items()}
        if name not in self:
            try:
                self.learn(name, self.maker.translate(name)[0])
            except UNTRANSLATED:
                self.keep(name, {}, refused=True)
        return self[name]

    def learn(self, name, module):
        if name not in self:
            self.keep(name, mesh_fit.ps_reads(module))

    def keep(self, name, reads, **more):
        self[name] = reads
        append(self.maker.store.reads, json.dumps({"name": name, "reads": reads, **more}) + "\n")


class Maker:
    """One worker: makes one shader at a time. Several can share a store, each with its own number."""

    def __init__(self, folder, number=0):
        self.store = Store(folder)
        self.tmp = os.path.join(self.store.own, "tmp", str(number))
        shutil.rmtree(self.tmp, ignore_errors=True)
        self.translator = {"translator": made_with()}
        self.reads, self.stages, self.pairs = Reads(self), {}, None

    def stage(self, name):
        part, _, stem = name.rpartition("/")
        if part:
            if part not in self.stages:
                self.stages[part] = read_json(os.path.join(self.store.spirv, part, "index.json"), {})
            return self.stages[part][stem]["stage"]
        with open(self.store.container(name), "rb") as f:
            data = f.read()
        return shader_carve.shader_model(data, shader_carve.parts(data))[0]

    def translate(self, name, two_lanes=True):
        """Translates the program: (path of the SPIR-V module, index entry, program, whether it has two console lanes in each thread, which
        `two_lanes` allows). The files lie as the tools expect them beside each other (shaders_vk/translator/make_game.py): the container,
        fssm/ or fspx/ and disasm/ in the part's folder, the module in spirv/."""
        part, _, stem = name.rpartition("/")
        stage, cpu = self.stage(name), CPU.get(part, "gfx1013")
        folder, spirv = os.path.join(self.tmp, "shaders", part or "dxbc"), os.path.join(self.tmp, "shaders", "spirv", part)
        listings = os.path.join(folder, "disasm")
        for d in (listings, os.path.join(folder, "fssm"), os.path.join(folder, "fspx"), spirv):
            os.makedirs(d, exist_ok=True)
        data = b""
        if os.path.exists(self.store.container(name)):
            with open(self.store.container(name), "rb") as f:
                data = f.read()
            with open(os.path.join(folder, stem + ".dxbc"), "wb") as f:
                f.write(data)
        native = os.path.join(self.store.parts, part, "fspx", stem) if part else ""
        if native and os.path.exists(native + ".code"):
            for kind in (".code", ".state", ".json"):
                shutil.copyfile(native + kind, os.path.join(folder, "fspx", stem + kind))
            meta = read_json(native + ".json", {})
            with open(native + ".code", "rb") as f:
                program = f.read()
            start, end = meta["code"]["start"], meta["code"]["end"]
            if end is None:
                raise ValueError("no s_endpgm")
            text, bad, _ = shader_disasm.disasm(program[start:end], cpu, "python", wave32=meta.get("wave32", True))
            with open(os.path.join(listings, stem + ".s"), "w", encoding="utf-8", newline="\n") as f:
                f.write(f"; {stem}  code 0x{start:x}..0x{end:x} (fspx), {cpu}, {bad} invalid words\n" + text)
        else:
            program = fssm_unpack.unpack(data)[0]
            if not program:
                raise ValueError("no program in the container")
            with open(os.path.join(folder, "fssm", stem + ".fssm"), "wb") as f:
                f.write(program)
            said = shader_disasm.one(os.path.join(folder, "fssm", stem + ".fssm"), listings, cpu, backend="python")
            if not os.path.exists(os.path.join(listings, stem + ".s")):
                raise ValueError(said)
        rdna2spirv._STAGES = {stem: stage}
        cap = rdna2spirv.MAX_SHARED_BYTES
        rdna2spirv.MAX_SHARED_BYTES = SHARED_BYTES.get(part, cap)
        listing, module = os.path.join(listings, stem + ".s"), os.path.join(spirv, stem + ".spv")
        try:
            entry = self.with_two_lanes(listing, module, TWO_LANES[stage]) if two_lanes and stage in TWO_LANES else None
            two_lanes = entry is not None
            if not two_lanes:
                text = rdna2spirv.translate(listing)
                entry = rdna2spirv.shader_meta(rdna2spirv.translate.last_gen, text)
                with open(module, "wb") as f:
                    f.write(spirv_asm.assemble(text, target_env="vulkan1.2"))
        finally:
            rdna2spirv.MAX_SHARED_BYTES = cap
        return module, json.loads(json.dumps(entry)), program, two_lanes

    def with_two_lanes(self, listing, module, form):
        """Writes the module in that form and returns its index entry, or None: it is not for waves of 64, or does what the form cannot do."""
        rdna2spirv.WAVE64_EMULATE = False
        try:
            text = rdna2spirv.translate(listing)
            shader = rdna2spirv.translate.last_gen
            if not shader.wave64 or form is lanes_cs and "OpGroupNonUniform" not in text:
                return None
            entry = rdna2spirv.shader_meta(shader, text)
            with open(module, "wb") as f:
                f.write(spirv_asm.assemble(text, target_env="vulkan1.2"))
            form.rewrite_file(module)
            form.note_meta(entry)
            return entry
        except UNTRANSLATED + (lanes_in_thread.Refused, StopIteration):
            return None
        finally:
            rdna2spirv.WAVE64_EMULATE = True

    def fit(self, name, module, entry):
        """How a mesh shader gets under Metal's limits (shaderc_msl/tools/mesh_fit.py)."""
        outs, declared = mesh_fit.mesh_outputs(module)
        if self.pairs is None:
            self.pairs = read_json(self.store.pairs, {})
        count = declared[0] if declared and declared[0] else entry.get("max_vertices", 128)
        return mesh_fit.fit_row(name, outs, count, 0, self.pairs.get(name), self.reads)

    def make(self, name):
        """Makes one shader and adds it to the store: {"name", "stage", "status": "ok" and the manifest's "row", the index's "entry" and
        the "line" of made.jsonl, or another status and the "error"}. After "stopped" (no room, no memory) it can be tried again."""
        stage, entry = "?", None
        try:
            stage = self.stage(name)
            if stage == "gs":
                return self.refuse(name, stage, "cross_fail", batch.NO_GEOMETRY_STAGE)
            module, entry, program, two_lanes = self.translate(name)
            if stage == "ps":
                self.reads.learn(name, module)
            r, fit, cas = self.compile(name, stage, module, entry, two_lanes)
            if two_lanes and r["status"] != "ok":
                module, entry, program, _ = self.translate(name, two_lanes=False)
                r, fit, cas = self.compile(name, stage, module, entry)
            if r["status"] != "ok":
                return self.refuse(name, stage, r["status"], r.get("error") or r["status"])
            with contextlib.suppress(FileNotFoundError):      # another worker with the same program was faster
                os.unlink(os.path.join(cas, r["key"][:2], r["key"] + ".json"))
            info = batch.text_mesh_info(r, fit["step"]) if fit else None
            route = ((info or {}).get("route") or batch.MESH_ROUTES.get(fit["step"])) if fit else None
            row = "\t".join(batch.manifest_fields(name, batch.manifest_entry(r, stage, route, info)))
            line = json.dumps({"name": name, "entry": entry})
            if entry.get("uses_code_base"):
                self.keep_code(program)
            append(self.store.manifest, row + "\n")
            append(self.store.made, line + "\n")
            return {"name": name, "stage": stage, "status": "ok", "row": row, "line": line, "entry": entry}
        except (OSError, MemoryError) as e:
            return {"name": name, "stage": stage, "status": "stopped", "error": "%s: %s" % (type(e).__name__, e)}
        except UNTRANSLATED + (RuntimeError,) as e:
            why = str(e) if isinstance(e, rdna2spirv.Unsupported) else "%s: %s" % (type(e).__name__, e)
            return self.refuse(name, stage, "untranslated" if entry is None else "driver_error", why, scripts.place(e))
        finally:
            shutil.rmtree(self.tmp, ignore_errors=True)

    def compile(self, name, stage, module, entry, two_lanes=False):
        """The Metal text of a module: (what shaderc_msl.compile_one says, how a mesh shader is made to fit, the folder of the texts)."""
        fit = self.fit(name, module, entry) if stage == "ms" else None
        trims = batch.fit_opts(fit) if fit else None
        options = batch.text_opts(batch.shader_opts({name: entry}, name, {name: trims} if trims else {},
                                                    os.path.join(self.tmp, "shaders", "dxbc")), stage, fit)
        cas = os.path.join(self.store.metal, "cas")
        try:
            r = shaderc_msl.compile_one(module, stage, cas, self.translator, {**options, "lanes": True} if two_lanes else options, tmp=self.tmp)
        except UNTRANSLATED + (RuntimeError,):
            if not two_lanes:
                raise
            r = {"status": "driver_error"}
        return r, fit, cas

    def keep_code(self, program):
        """For a shader that reads constants beside its code (portable/src/shader_library.h, ShaderLibrary::code)."""
        folder = os.path.join(self.store.spirv, "code")
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(self.tmp, "code"), "wb") as f:
            f.write(program)
        os.replace(f.name, os.path.join(folder, sha256(program)))

    def refuse(self, name, stage, status, why, place=""):
        why = re.sub(r"\s+", " ", why).strip()[:160] or status
        append(self.store.unsupported, "\t".join([name, stage, status, why, place]) + "\n")
        return {"name": name, "stage": stage, "status": status, "error": why + place}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("package")
    ap.add_argument("store")
    ap.add_argument("--exe", default="")
    ap.add_argument("--make", nargs="*", default=[], help="shaders to make, or all")
    a = ap.parse_args()
    print({**prepare(a.package, a.exe, a.store, lambda *p: print("%s: %d of %d" % p)), "first": ()})
    names = remaining(a.store) if a.make == ["all"] else a.make
    maker = Maker(a.store)
    for name in names:
        r = maker.make(name)
        print(r["status"], name, r.get("error", ""))


if __name__ == "__main__":
    main()
