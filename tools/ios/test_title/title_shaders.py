"""The test title's shaders: rdna2/*.s as the console's programs, in its containers."""
import os

import console_files as C

HERE = os.path.dirname(os.path.abspath(__file__))
# name: (source, 32 lanes a wave, components of the TEXCOORD between vertex and pixel shader)
SHADERS = {
    "FullscreenVs": ("fullscreen_vs", False, 2),
    "BackgroundPs": ("background_ps", False, 2),
    "TriangleVs": ("triangle_vs", False, 4),
    "TrianglePs": ("triangle_ps", False, 4),
    "QuadVs": ("quad_vs", False, 2),
    "QuadPs": ("quad_ps", True, 2),
    "WavesCs": ("waves_cs", True, 0),
}


def stage(name):
    return name[-2:].lower()


def signatures(name):
    """The parts of the container that say what the shader takes and gives."""
    between = lambda register: ("TEXCOORD", 0, 0, C.FLOAT, register, SHADERS[name][2])
    if stage(name) == "vs":
        return [C.signature(b"ISG1", [("SV_VertexID", 0, C.VERTEX_ID, C.UINT, 0, 1)]),
                C.signature(b"OSG1", [("SV_Position", 0, C.POSITION, C.FLOAT, 0, 4), between(1)])]
    if stage(name) == "ps":
        return [C.signature(b"ISG1", [between(0)]), C.signature(b"OSG1", [("SV_Target", 0, C.TARGET, C.FLOAT, 0, 4)])]
    return []


def code(name):
    source, wave32, _ = SHADERS[name]
    return C.assemble(os.path.join(HERE, "rdna2", source + ".s"), wave32)


def program(name):
    _, wave32, components = SHADERS[name]
    return C.fssm(code(name), wave32, inputs=[(components, False)] if stage(name) == "ps" else (),
                  dispatch=C.dispatch_words((8, 8, 1)) if stage(name) == "cs" else None)


def container(name):
    return C.container(program(name), stage(name), *signatures(name))
