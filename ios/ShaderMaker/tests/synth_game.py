"""A game folder in the shape of the user's, made of programs of our own (no game data), for maker_test.py: an archive with shaders of
every stage and a pipeline library, an executable and two DLLs with shaders inside. Needs llvm-mc for the programs' assembly."""
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
TITLE = os.path.join(ROOT, "tools", "ios", "test_title")
MESHES = os.path.join(ROOT, "shaderc_msl", "tests", "text_store", "wave64")
sys.path[:0] = [TITLE]
import console_files as C  # noqa: E402
import title_shaders  # noqa: E402

EXE = "synthetic.exe"
POSITION, TARGET = ("SV_Position", 0, C.POSITION, C.FLOAT, 0, 4), ("SV_Target", 0, C.TARGET, C.FLOAT, 0, 4)


def coordinates(count, first=1):
    return [("TEXCOORD", i, 0, C.FLOAT, first + i, 4) for i in range(count)]


def sum_ps(attributes):
    """The code of a pixel shader whose colour is the sum of all its attributes."""
    lines = ["v_mov_b32_e32 v%d, 0" % r for r in range(2, 6)]
    for a in range(attributes):
        for c in range(4):
            lines += ["v_interp_p1_f32_e32 v6, v0, attr%d.%s" % (a, "xyzw"[c]), "v_interp_p2_f32_e32 v6, v1, attr%d.%s" % (a, "xyzw"[c]),
                      "v_add_f32_e32 v%d, v%d, v6" % (2 + c, 2 + c)]
    return assembled("\n".join(lines + ["exp mrt0 v2, v3, v4, v5 done vm", "s_endpgm", ""]), False)


def assembled(text, wave32):
    with tempfile.NamedTemporaryFile("w", suffix=".s") as f:
        f.write(text)
        f.flush()
        return C.assemble(f.name, wave32)


def runtime_info(stage):
    """A PSV0 part that only names the stage, as the shaders inside an executable have."""
    info = bytearray(52)
    info[24] = C.STAGES[stage]
    return C.part(b"PSV0", struct.pack("<I", len(info)) + bytes(info))


def write(folder, broken=False, without=(), changed=None):
    """Writes the folder. Returns {name of a shader in the archive: its stage}. `broken` adds two that nobody can make: BrokenPs with
    a word that is no instruction, and AnyGs of a stage Metal does not have. `without`: names to leave out. `changed`: {name: another
    name whose container it has}."""
    own = lambda name, wave32=False: C.assemble(os.path.join(HERE, "programs", name + ".s"), wave32)
    mesh = lambda name: C.assemble(os.path.join(MESHES, name + ".s"), False)
    code = {name: title_shaders.code(name) for name in title_shaders.SHADERS}
    code.update(LeafMs=mesh("wave64_ms_leaf"), CountMs=mesh("wave64_ms_count"), ManyMs=mesh("wave64_ms_many"), FewPs=sum_ps(2),
                ManyPs=sum_ps(24), LayoutVs=own("layout_vs"), TablePs=own("table_ps"), SharedCs=own("shared_cs"),
                LanesCs=own("lanes_cs"), BuffersCs=own("buffers_cs"), HalfCs=own("half_cs"))
    target = C.signature(b"OSG1", [TARGET])
    shared = dict(registers=16, groups=1, shared=20000)
    box = {name: title_shaders.container(name) for name in title_shaders.SHADERS}
    for name, size, threads in (("LeafMs", 64, 64), ("CountMs", 64, 64), ("ManyMs", 126, 128)):
        box[name] = C.container(C.fssm(code[name], False), "ms", C.mesh_limits(size, size, (threads, 1, 1)))
    for name, count in (("FewPs", 2), ("ManyPs", 24), ("TablePs", 1)):
        box[name] = C.container(C.fssm(code[name], False, inputs=[(4, False)] * count), "ps",
                                C.signature(b"ISG1", coordinates(count, 0)), target)
    layout = [("POSITION", 0, 0, C.FLOAT, 0, 3), ("TEXCOORD", 0, 0, C.FLOAT, 1, 2)]
    box["LayoutVs"] = C.container(C.fssm(code["LayoutVs"], False), "vs", C.signature(b"ISG1", layout),
                                  C.signature(b"OSG1", [POSITION] + coordinates(1)))
    box["SharedCs"] = C.container(C.fssm(code["SharedCs"], False, dispatch=C.dispatch_words((64, 1, 1), **shared)), "cs")
    for name, threads in (("LanesCs", 128), ("BuffersCs", 64), ("HalfCs", 64)):
        box[name] = C.container(C.fssm(code[name], False, dispatch=C.dispatch_words((threads, 1, 1), registers=16, groups=1)), "cs")
    made = {name: title_shaders.stage(name) for name in box}
    box["TrianglePsAgain"], made["TrianglePsAgain"] = box["TrianglePs"], "ps"                 # one container under two names
    box.update({name: box[other] for name, other in (changed or {}).items()})
    if broken:
        box["AnyGs"], made["AnyGs"] = C.container(C.fssm(code["LayoutVs"], True), "gs"), "gs"
        box["BrokenPs"], made["BrokenPs"] = C.container(C.fssm(struct.pack("<2I", 0xEEEEEEEE, 0xBF810000), False), "ps", target), "ps"

    named = lambda name: (code[name], box[name][4:20])                                        # the container's digest
    draws = [("LeafMs", "FewPs"), ("CountMs", "FewPs"), ("ManyMs", "ManyPs"), ("TriangleVs", "TrianglePs"), ("LayoutVs", "FewPs")]
    graphics = [{title_shaders.stage(n): named(n) for n in pair} for pair in draws] + [{"ps": (sum_ps(1), C.digest(b"not in the archive"))}]
    waves = [C.dispatch_state((8, 8, 1), True, registers=16), C.dispatch_state((8, 4, 1), True, registers=16)]
    compute = [(code["WavesCs"], waves[0], named("WavesCs")[1]), (code["WavesCs"], waves[1], named("WavesCs")[1]),
               (code["SharedCs"], C.dispatch_state((64, 1, 1), False, **shared), named("SharedCs")[1])]
    os.makedirs(folder, exist_ok=True)
    files = {"shaders.rpf": C.archive([(n, c) for n, c in box.items() if n not in without], C.library(graphics, compute))}
    inside = lambda *containers: b"MZ" + bytes(510) + b"".join(c + bytes(-len(c) % 16 + 64) for c in containers)
    stages = [(name, title_shaders.stage(name)) for name in ("QuadVs", "QuadPs")]
    files[EXE] = inside(*(C.container(title_shaders.program(n), s, runtime_info(s), *title_shaders.signatures(n)) for n, s in stages))
    files["amd_fidelityfx_upscaler_xbox.dll"] = inside(*(C.fspx_container(c, s) for c, s, _ in compute[1:]))
    files["XboxBvhBuilder.dll"] = inside(box["WavesCs"], box["SharedCs"])
    for name, data in files.items():
        with open(os.path.join(folder, name), "wb") as f:
            f.write(data)
    return {n: s for n, s in made.items() if n not in without}
