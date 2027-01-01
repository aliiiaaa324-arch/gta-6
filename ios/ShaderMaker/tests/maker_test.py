#!/usr/bin/env python3
"""The shader maker of the phone (../maker.py) against the computer's tools (what tools/ios/build_shader_corpus.py runs), on a game
folder of our own programs (synth_game.py): the same shaders, the same index entries, the same Metal texts. Then what a phone does to
it: stops in the middle, damaged last lines, another version of the game, several workers.

  LLVM_MC=llvm-mc-18 SHADERC_SPIRV_CROSS=/path/to/spirv-cross python3 -B ios/ShaderMaker/tests/maker_test.py [--app PROGRAMS] [--keep FOLDER]
Needs llvm-mc and llvm-objcopy, SPIRV-Tools and a SPIRV-Cross that writes Metal mesh shaders. PROGRAMS is the folder with
shader_maker_test.cpp and scripts_test.cpp built."""
import argparse
import concurrent.futures
import contextlib
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest.mock
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path[:0] = [HERE, os.path.dirname(HERE), os.path.join(ROOT, "tools", "ios"), os.path.join(ROOT, "shaders_vk", "translator")]
import build_shader_corpus  # noqa: E402
import bundle_python  # noqa: E402
import maker  # noqa: E402
import scripts  # noqa: E402
from maker import batch  # noqa: E402
import synth_game  # noqa: E402
import synth_textures  # noqa: E402

failures = 0


def check(ok, what, *details):
    global failures
    failures += not ok
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else ": " + " ".join(map(str, details))[:2000]), flush=True)


def by_computer(game, out):
    """The base translation, the faster form of those for waves of 64 lanes, and the Metal texts. Returns the folders of the modules and of the
    store, and the names in that form."""
    paths = build_shader_corpus.Paths(out)
    build_shader_corpus.link_tree(game, os.path.join(game, synth_game.EXE), paths.game)
    shaders = "import sys; sys.path[:0] = [%r]; import make_game; make_game.shaders(%r, %r, 4, emulate=True, fallbacks=('--f16-interp-fallback',))"
    command = [sys.executable, "-B", "-c", shaders % (os.path.join(ROOT, "shaders_vk", "translator"), paths.game, paths.work)]
    steps, environment = ["pairs", "mesh sizes", "lanes", "metal"], build_shader_corpus.tool_env(None)
    for step in ["translate"] + steps:
        if step in steps:
            command = build_shader_corpus.commands(paths, sys.executable, 4, game)[step]
        if step == "lanes":
            build_shader_corpus.write_lines(paths.lanes_names, build_shader_corpus.wave64_names(paths.base))
        r = subprocess.run(command, capture_output=True, text=True, env=environment)
        if r.returncode:
            raise SystemExit("the computer's step %s failed:\n%s%s" % (step, r.stdout[-3000:], r.stderr[-3000:]))
    return paths.base, paths.metal_work, entries_of(paths.lanes)


def profile_by_computer(game, out):
    """The texture profile (step "textures")."""
    paths = build_shader_corpus.Paths(out)
    build_shader_corpus.copy_history_tools(paths)
    r = subprocess.run(build_shader_corpus.commands(paths, sys.executable, 1, game)["textures"], capture_output=True, text=True)
    check(r.returncode == 0, "the computer makes the texture profile", r.stdout + r.stderr)
    with open(paths.history, "rb") as f:
        return f.read()


def entries_of(spirv):
    found = {}
    for part in ("", "exe", "fspx", "bvh", "library"):
        path = os.path.join(spirv, part, "index.json")
        if os.path.exists(path):
            with open(path) as f:
                found.update({(part + "/" if part else "") + n: e for n, e in json.load(f).items()})
    return found


def entries_made(store):
    return {row["name"]: row["entry"] for row in map(json.loads, maker.lines(store.made))}


def rows_of(metal, run=os.path.join("runs", "main")):
    """name: (the columns that say how a shader is used, its texts) and the names without a row."""
    rows, columns = {}, batch.MANIFEST_COLUMNS[2:].split()
    text = lambda path: b"" if path == "-" else unpacked(os.path.join(metal, path))
    for line in open(os.path.join(metal, run, "manifest.tsv")):
        if not line.startswith("#"):
            row = dict(zip(columns, line.rstrip("\n").split("\t")))
            texts = [text(row.pop(c)) for c in ("metallib", "split_metallib", "split_object_metallib")]
            del row["key"]                  # of the tools that made it, whose versions differ
            rows[row["name"]] = row, texts
    refused = [line.split("\t")[0] for line in open(os.path.join(metal, run, "unsupported.tsv")) if not line.startswith("#")]
    return rows, refused


def unpacked(path):
    with open(path, "rb") as f:
        data = f.read()
    text = zlib.decompress(data[8:])
    assert data[:4] == b"MSLZ" and struct.unpack_from("<I", data, 4)[0] == len(text)
    return text


def text_of(path):
    with open(path) as f:
        return f.read()


def make(store, names, number=0):
    worker = maker.Maker(store, number)
    return {name: worker.make(name) for name in names}


def make_all(store):
    return make(store.folder, text_of(store.order).split())


def compare(work):
    game = os.path.join(work, "game")
    expected = synth_game.write(game)
    synth_textures.write(game)
    spirv, metal, faster = by_computer(game, os.path.join(work, "computer"))
    store = maker.Store(os.path.join(work, "phone"))
    result = maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    results = make_all(store)
    computer, listed = {**entries_of(spirv), **faster}, store.entries()
    made = entries_made(store)
    check(result["new"] and result["shaders"] == len(listed), "the list is new", result)
    check(all(listed.get(n, {}).get("stage") == s and not listed[n]["made"] for n, s in expected.items()), "every shader of the archive is in it")
    check({"LeafMs", "CountMs", "ManyMs", "LanesCs", "HalfCs"} == set(faster), "the computer makes the faster form of those for waves of 64", set(faster))
    check(set(made) == set(computer) and set(expected) <= set(made), "both ways translate the same shaders", set(made) ^ set(computer),
          set(expected) - set(made))
    for name in sorted(made):
        ours, theirs = dict(made[name]), dict(computer.get(name, {}))
        for e in (ours, theirs):
            for key in ("src_sha256", "spv"):         # the listing's digest and the module's name: neither is on the phone
                e.pop(key, None)
        check(ours == theirs, "index entry of " + name, {k: (ours.get(k), theirs.get(k)) for k in {*ours, *theirs} if ours.get(k) != theirs.get(k)})
        known = {k: v for k, v in listed[name].items() if k != "made"}
        check(all(theirs.get(k, []) == v for k, v in known.items()), "and what the list knows before", known, theirs)
    (ours, left), (theirs, theirs_left) = rows_of(store.metal), rows_of(metal)
    check(set(ours) == set(theirs) == set(made), "both stores have a row for each", set(ours) ^ set(theirs))
    for name in sorted(set(ours) & set(theirs)):
        (row, texts), (their_row, their_texts) = ours[name], theirs[name]
        check(row == their_row, "manifest row of " + name, {c: (row[c], their_row[c]) for c in row if row[c] != their_row[c]})
        check(texts == their_texts and texts[0], "Metal text of %s (%d bytes)" % (name, sum(map(len, texts))))
    check(left == theirs_left == [], "and none is left out", left, theirs_left)
    for file in ("native_hashes.txt", "wave64_emulate.txt"):
        check(text_of(os.path.join(store.spirv, file)) == text_of(os.path.join(spirv, file)), file)
    check(all(r["status"] == "ok" for n, r in results.items() if n in expected), "every shader is made",
          {n: r["error"] for n, r in results.items() if r["status"] != "ok"})
    return store


def cut_last_line(path):
    with open(path, "r+b") as f:
        f.truncate(os.path.getsize(path) - 7)


def after_a_stop(game, store):
    """The app can end at any moment, and iOS ends it without a word."""
    exe, names = os.path.join(game, synth_game.EXE), set(text_of(store.order).split())
    rows = rows_of(store.metal)[0]
    cut_last_line(store.manifest)
    cut_last_line(store.made)
    result = maker.prepare(game, exe, store.folder)
    check(not result["new"] and result["made"] == len(names) - 1, "a shader whose last line is cut is made again, the others stay", result)
    lost = names - set(rows_of(store.metal)[0])
    check(all(r["status"] == "ok" for r in make(store.folder, lost).values()) and rows_of(store.metal)[0] == rows, "and comes out the same")

    os.utime(os.path.join(game, "shaders.rpf"), (1, 1))        # the list must be made again
    steps = []
    try:
        maker.prepare(game, exe, store.folder, lambda *step: steps.append(step), lambda: len(steps) > 3)
        check(False, "a stop is heard")
    except maker.Stopped:
        with open(store.state) as f:
            check("files" not in json.load(f), "a stopped list is not taken for a whole one")
    result = maker.prepare(game, exe, store.folder)
    check(result["new"] and result["made"] == len(names) and rows_of(store.metal)[0] == rows, "the next start finishes it and keeps every shader", result)


def results(store):
    """A shader that an older app made is kept on the phone until maker.EDITION is raised (results.txt)."""
    rows, _ = rows_of(store.metal)
    made = [[name, rows[name][0], [hashlib.sha256(t).hexdigest() for t in rows[name][1]], entry] for name, entry in sorted(entries_made(store).items())]
    now = "%d %s" % (maker.EDITION, hashlib.sha256(json.dumps(made, sort_keys=True).encode()).hexdigest())
    check(now == text_of(os.path.join(HERE, "results.txt")).strip(), "the shaders come out as they did. If they should not: raise EDITION in maker.py "
          "when those that phones have made are to be made again, and write this into results.txt", now)


def another_version(work, store):
    """The user puts in an update of the game: only what changed is made again."""
    game = os.path.join(work, "update")
    synth_game.write(game, broken=True, without=("QuadPs",), changed={"BackgroundPs": "TrianglePs"})
    before = rows_of(store.metal)[0]
    result = maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    rows, refused = rows_of(store.metal)
    check(set(before) - set(rows) == {"QuadPs", "BackgroundPs"} and result["new"], "the other shaders stay", set(before) ^ set(rows))
    check(refused == ["AnyGs"], "a geometry shader is refused without a try", refused)
    results = make(store.folder, ["BackgroundPs", "BrokenPs", "AnyGs"])
    check([r["status"] for r in results.values()] == ["ok", "untranslated", "cross_fail"], "the changed one is made, the broken one is not", results)
    check(rows_of(store.metal)[0]["BackgroundPs"][1] == before["TrianglePs"][1], "from its new program")
    again = maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    check(sorted(rows_of(store.metal)[1]) == ["AnyGs", "BrokenPs"] and again["refused"] == 1, "each refused shader is written down once", again)

    with open(store.state) as f:
        state = json.load(f)
    maker.write(store.state, json.dumps({**state, "scripts": "older"}))
    result = maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    check(result["made"] == again["made"] and result["refused"] == 0 and maker.remaining(store.folder, result["first"])[0] == "BrokenPs",
          "a newer app keeps the shaders and tries the refused one again, first", result)
    maker.write(store.state, json.dumps({**state, "edition": 0}))
    result = maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    check(result["made"] == 0 and result["refused"] == 0, "one that makes them better makes every shader again", result)


def unfit_files(work):
    """A shaders.rpf that is not there, empty, cut off by zeros or another file: a sentence for the person, and no trace of the script."""
    game, folder = os.path.join(work, "unfit"), os.path.join(work, "unfit_store")
    os.makedirs(game)
    exe, archive = os.path.join(game, synth_game.EXE), os.path.join(game, "shaders.rpf")
    open(exe, "wb").close()
    noise = b"".join(hashlib.sha256(b"%d" % i).digest() for i in range(1 << 15))
    for content, said in ((None, "shaders.rpf is not in the game's folder."), (b"", "shaders.rpf is empty: its download or copy did not finish."),
                          (noise, "shaders.rpf (1.0 MB) has no shader in it: it is damaged, or it is another file."),
                          (noise + bytes(3 * len(noise)), "shaders.rpf (4.2 MB) has no shader in it, and about 75% of it is empty: its download or copy did not finish.")):
        if content is not None:
            with open(archive, "wb") as f:
                f.write(content)
        try:
            maker.prepare(game, exe, folder)
            check(False, "a file without shaders is refused", said)
        except maker.Unfit as e:
            check(scripts.tell(e) == said, "it says what is wrong with the file", scripts.tell(e), said)


def format_tables():
    """What a typed read looks up says the same of a format as the format's own row: component c is channel c mod n."""
    gen = maker.rdna2spirv.Gen
    table, wrong = gen.fmt_layout_table(), []
    for code in range(128):
        size, kind, widths = gen.FORMATS.get(code, (0, None, ()))
        first, second = table[2 * code:2 * code + 2]
        channels = [widths[c % len(widths)] if widths else 0 for c in range(4)]
        starts = [sum(widths[:c % len(widths)]) if widths else 0 for c in range(4)]
        read = [(first >> 12 & 63, 0)] + [(v & 31, v >> 5 & 63) for v in (first >> 18, second, second >> 11)]
        if widths[:1] == (32,):
            read[1:] = zip(channels[1:], starts[1:])            # these take whole dwords and no fields
        if (first & 15, first >> 4 & 7, first >> 7 & 31) != (gen.FMT_KINDS.get(kind, gen.FMT_NONE), len(widths), size) or read != list(zip(channels, starts)):
            wrong.append(code)
    check(not wrong, "the table of a typed read has every buffer format as it is", wrong)


def several_workers(work, done):
    """Three workers share a store."""
    game, store = os.path.join(work, "game"), maker.Store(os.path.join(work, "workers"))
    maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    names = text_of(store.order).split()
    with concurrent.futures.ProcessPoolExecutor(3) as pool:
        for future in [pool.submit(make, store.folder, names[n::3], n) for n in range(3)]:
            future.result()
    check(rows_of(store.metal) == rows_of(done.metal), "three workers make the same store")


def same_program_at_once(work):
    """Two workers make shaders of one program: the first is done, and deletes its note right when the second opens it."""
    game, store = os.path.join(work, "game"), maker.Store(os.path.join(work, "same_program"))
    maker.prepare(game, os.path.join(game, synth_game.EXE), store.folder)
    name, unlink, gone = text_of(store.order).split()[0], os.unlink, []

    def first_keeps(path, **more):
        if not str(path).endswith(".json"):
            unlink(path, **more)

    def second_comes_late(path, *more, **named):
        if str(path).endswith(".json") and not more and os.path.exists(path):
            gone.append(path)
            unlink(path)
        return open(path, *more, **named)

    with unittest.mock.patch.object(maker.os, "unlink", first_keeps):
        first = maker.Maker(store.folder, 0).make(name)
    with unittest.mock.patch.object(maker.shaderc_msl, "open", second_comes_late, create=True):
        second = maker.Maker(store.folder, 1).make(name)
    check(gone and first["status"] == second["status"] == "ok" and first["row"] == second["row"],
          "a worker whose note another one deletes makes the shader itself", gone, second)


def in_the_app(work, done, programs):
    """tests/shader_maker_test.cpp and scripts_test.cpp: the same maker inside a program, as the app has it."""
    game, store, other = os.path.join(work, "game"), maker.Store(os.path.join(work, "app")), maker.Store(os.path.join(work, "scripts"))
    paths = ":".join([p for p in sys.path if p.endswith("lib-dynload") or os.path.isfile(os.path.join(p, "os.py"))] + [os.path.dirname(HERE)])
    exe = os.path.join(game, synth_game.EXE)
    run = lambda name, *more: subprocess.run([os.path.join(programs, name), paths, os.path.join(work, name + "-cache"), *more], capture_output=True, text=True, timeout=300)
    broken = os.path.join(work, "broken")
    synth_game.write(broken, broken=True)
    for path, data in (("data/ttdb/no.ttpf", b"RDS5" + bytes(300)), ("good/no.ttpf", b""), ("good/a.ttpf", None)):
        os.makedirs(os.path.dirname(os.path.join(broken, path)), exist_ok=True)
        if data is None:
            shutil.copyfile(os.path.join(game, "data", "ttdb", "a.ttpf"), os.path.join(broken, path))
        else:
            with open(os.path.join(broken, path), "wb") as f:
                f.write(data)
    with concurrent.futures.ThreadPoolExecutor(3) as beside:
        profile = beside.submit(profile_by_computer, game, os.path.join(work, "computer"))
        translator = os.path.join(ROOT, "shaders_vk", "translator", "tools", "rdna2spirv.py")
        changes = beside.submit(run, "scripts_test", translator, game, exe, other.folder)
        r = run("shader_maker_test", game, exe, store.folder, "3", broken)
    for what, r, made in ("the maker works inside a program", r, store), ("so does one whose scripts are changed", changes.result(), other):
        print("".join("      " + line + "\n" for line in (r.stdout + r.stderr).splitlines()), end="")
        check(r.returncode == 0, what, r.returncode)
        check(rows_of(made.metal) == rows_of(done.metal) and entries_made(made) == entries_made(done), "and makes the same store")
    with open(os.path.join(store.folder, "apple", "bcpack", "history.bcph"), "rb") as f:
        check(f.read() == profile.result(), "and the same texture profile")


def changed_texture_script(work):
    """What the profile was made with says so, and the shaders do not."""
    table = os.path.join(work, "table")
    maker.write(table, "ttpf_mips.py\tabc/ttpf_mips.py\n")
    code = "import scripts; scripts.use(%r); import maker; print(maker.made_with() == maker.tools_digest(), maker.made_with(True)[len(maker.tools_digest(True)):])"
    r = subprocess.run([sys.executable, "-B", "-c", code % table], capture_output=True, text=True, env={**os.environ, "PYTHONPATH": os.path.dirname(HERE)})
    check(r.stdout.split() == ["True", "+ttpf_mips:abc"], "a changed texture script makes the profile anew, and no shader", r.stdout, r.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--app")
    ap.add_argument("--keep")
    a = ap.parse_args()
    with contextlib.ExitStack() as stack:
        work = a.keep or stack.enter_context(tempfile.TemporaryDirectory())
        shutil.rmtree(work, ignore_errors=True)
        names = [{os.path.basename(p) for p in bundle_python.scripts([first])} for first in ("maker", "textures")]
        check(names[1] - names[0] == maker.TEXTURE_SCRIPTS, "maker.py knows the scripts that no shader depends on", (names[1] - names[0]) ^ maker.TEXTURE_SCRIPTS)
        store = compare(work)
        results(store)
        unfit_files(work)
        format_tables()
        several_workers(work, store)
        same_program_at_once(work)
        changed_texture_script(work)
        if a.app:
            in_the_app(work, store, os.path.abspath(a.app))
        after_a_stop(os.path.join(work, "game"), store)
        another_version(work, store)
    print("%d checks failed" % failures if failures else "all checks pass")
    return failures != 0


if __name__ == "__main__":
    sys.exit(main())
