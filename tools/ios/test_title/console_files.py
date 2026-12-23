"""Writes files in the shape of the console's shader files, for programs of our own: the program format FSSM, the container DXBC, and
the archive shaders.rpf with its pipeline library. shaders_vk/translator/tools reads them (fssm_unpack.py, fssm_header.py,
shader_carve.py, shader_library.py); the layouts are described there. No game data in or out."""
import hashlib
import struct
import subprocess
import tempfile
import zlib

STAGES = {"ps": 0, "vs": 1, "gs": 2, "cs": 5, "ms": 13}
SLOTS = {"ps": 0, "vs": 1, "ms": 2}
NONE = 0xFFFFFFFF
UINT, FLOAT = 1, 3                          # component types and system values of a signature; 0 is no system value
POSITION, VERTEX_ID, TARGET = 1, 6, 64


def assemble(path, wave32, mc="llvm-mc-18", objcopy="llvm-objcopy-18"):
    """The code of an RDNA2 assembly file."""
    with tempfile.TemporaryDirectory() as t:
        size = [] if wave32 else ["-mattr=-wavefrontsize32,+wavefrontsize64"]
        for command in ([mc, "-triple=amdgcn--amdpal", "-mcpu=gfx1013", *size, "-filetype=obj", "-o", t + "/a.o", path],
                        [objcopy, "-O", "binary", "--only-section=.text", t + "/a.o", t + "/a.bin"]):
            r = subprocess.run(command, capture_output=True, text=True)
            if r.returncode:
                raise SystemExit("%s: %s" % (path, r.stderr[:2000]))
        with open(t + "/a.bin", "rb") as f:
            return f.read()


def fssm(code, wave32, inputs=(), dispatch=None):
    """A program. `inputs`: (components, flat) of a pixel shader's attributes in their order. `dispatch`: a compute shader's
    dispatch_words()."""
    start = 0x300
    h = bytearray(start + 0x28)
    h[:6] = b"FSSM\1\1"
    struct.pack_into("<2Q", h, 0xC0, start, 0x28 + len(code))
    struct.pack_into("<I", h, 0xD4, 0x20 if wave32 else 0)
    struct.pack_into("<Q", h, 0xE8, start + 0x28 + len(code))
    if dispatch:
        struct.pack_into("<4I", h, 0x138, *dispatch)
    for i, (components, flat) in enumerate(inputs):
        struct.pack_into("<8B", h, 0x138 + 8 * i, 6, 16 + i, (1 << components) - 1, 0, 0, 0, i, 1 if flat else 2)
    return bytes(h) + code + struct.pack("<4I", *[0xBF9F0000] * 4) + struct.pack("<5I", 0, 0, NONE, 0, 0)


def dispatch_words(threads, registers=16, groups=3, shared=0):
    """COMPUTE_PGM_RSRC2 and the group size: `registers` user registers, then the group numbers of the bits x, y, z in `groups`;
    `shared` bytes of group memory."""
    numbers = 2 if threads[2] > 1 else 1 if threads[1] > 1 else 0
    return (registers << 1 | groups << 7 | numbers << 11 | (shared + 511) // 512 << 15, *threads)


def dispatch_state(threads, wave32, **words):
    """A compute pipeline's state blob in the library: the 28 bytes an FSPX kind-0 entry has."""
    rsrc2, x, y, z = dispatch_words(threads, **words)
    return struct.pack("<7I", 0, 0, 0, x | y << 16, z | wave32 << 20, 31, rsrc2)


def part(tag, data):
    data += bytes(-len(data) % 4)
    return tag + struct.pack("<I", len(data)) + data


def signature(tag, rows):
    """An ISG1 or OSG1 part; `rows`: (semantic, its index, system value, component type, register, components)."""
    names, table, first = b"", b"", 8 + 32 * len(rows)
    for semantic, index, value, kind, register, components in rows:
        mask = (1 << components) - 1
        table += struct.pack("<6I2BHI", 0, first + len(names), index, value, kind, register, mask, mask if tag == b"ISG1" else 0, 0, 0)
        names += semantic.encode() + b"\0"
    return part(tag, struct.pack("<2I", len(rows), 8) + table + names)


def mesh_limits(vertices, primitives, threads):
    """The PSV0 part of a mesh shader that makes triangles."""
    info = bytearray(52)
    struct.pack_into("<3I2H", info, 0, 0, 0, 0, vertices, primitives)
    info[24], info[27] = STAGES["ms"], 2
    struct.pack_into("<3I", info, 36, *threads)
    return part(b"PSV0", struct.pack("<I", len(info)) + bytes(info))


def digest(program):
    """The 16 bytes the console names a container by."""
    return hashlib.md5(program).digest()


def dxbc(program, parts):
    """A DXBC container of `parts`, with the HASH part that names it after its program."""
    parts = [*parts[:-1], part(b"HASH", struct.pack("<I", 0) + digest(program)), parts[-1]]
    at, offsets = 32 + 4 * len(parts), []
    for p in parts:
        offsets.append(at)
        at += len(p)
    return b"DXBC" + digest(program) + struct.pack("<3I", 1, at, len(parts)) + struct.pack("<%dI" % len(parts), *offsets) + b"".join(parts)


def container(program, stage, *parts):
    """The container of one FSSM program, with its signatures."""
    packed = zlib.compress(program, 9)
    entries = [(0x12, digest(program)), (0x0D, b"XBCH" + struct.pack("<5I", 0, len(packed), 0, len(program), 0) + packed)]
    head = struct.pack("<2HI", 0x66, STAGES[stage], 0) + b"DXIL" + struct.pack("<3I", 0x106, 16, 0)
    first, table, body = 12 + 12 * len(entries), b"", b""
    for tag, data in entries:
        table += struct.pack("<3I", tag, len(head) + first + len(body), len(data))
        body += data + bytes(-len(data) % 4)
    return dxbc(program, [*parts, part(b"DXIL", head + b"XDAT" + struct.pack("<2I", len(entries), first) + table + body)])


def hashed(code):
    """A compute program as the pipeline library and the upscaler's DLL have it: behind three instructions that carry a hash."""
    return b"".join(struct.pack("<3I", 0xD5800000, 0x03FF0100, word) for word in struct.unpack("<3I", digest(code)[:12])) + code


def fspx_container(code, state):
    """The container of one program of the upscaler's DLL, with its dispatch_state()."""
    code = hashed(code)
    head = b"FSPX" + struct.pack("<3I", 1, 2, 48 + len(state) + len(code))
    head += struct.pack("<8I", 0, 48, len(state), 0, 6, 48 + len(state), len(code), 0)
    return dxbc(code, [part(b"ACCC", head + state + code)])


def library(graphics, compute):
    """A pipeline library. `graphics`: [{stage: (code, digest of its container)}]; `compute`: [(code, dispatch_state(), digest)]."""
    blobs, programs = [], []

    def index(table, data):
        if data not in table:
            table.append(data)
        return table.index(data)

    def layout(kind, words, name):
        return index(blobs, struct.pack("<%dI" % words, kind, *[0] * (words - 2), 0x40) + struct.pack("<I", 0x43) + name)

    rows = b""
    for n, stages in enumerate(graphics):
        pairs = [NONE] * 14
        for stage, (code, name) in stages.items():
            pairs[2 * SLOTS[stage]:2 * SLOTS[stage] + 2] = index(programs, hashed(code)), layout(2, 4, name)
        rows += struct.pack("<Q2I", 0x1000 + n, index(blobs, b"state %d" % n), NONE) + bytes(40) + struct.pack("<14I", *pairs)
    for n, (code, state, name) in enumerate(compute):
        rows += struct.pack("<Q4I", 0x2000 + n, index(blobs, state), NONE, index(programs, hashed(code)), layout(3, 6, name))
    tables, data = b"", []
    for table, step in ((blobs, 4), (programs, 256)):
        out = b""
        for item in table:
            tables += struct.pack("<2I", len(out), len(item))
            out += item + bytes(-len(item) % step)
        data.append(out)
    head = b"PS\0\x09" + b"synthetic".ljust(32, b"\0") + b"0.0.0".ljust(36, b"\0")
    counts = struct.pack("<Q6I", 1, len(graphics), len(compute), len(blobs), len(programs), len(data[0]), len(data[1]))
    return (head + counts).ljust(0x80, b"\0") + rows + tables + b"".join(data)


def archive(containers, pipelines=b""):
    """shaders.rpf: a table of contents that says nothing, the containers by name, and the library in blocks of 64 KiB."""
    out = b"9FPR" + hashlib.sha256(b"table of contents").digest() + b"\0"
    for n, (name, data) in enumerate(containers):
        deflate = zlib.compressobj(9, zlib.DEFLATED, -15)
        packed = deflate.compress(data) + deflate.flush()
        out += name.encode() + b"\0" + struct.pack("<B4I", 1, len(packed), n, len(packed), len(data)) + packed
    for at in range(0, len(pipelines), 1 << 16):
        out += zlib.compress(pipelines[at:at + (1 << 16)], 9)
    return out
