"""Texture pools (.ttpf) with random contents, no game data, for maker_test.py: the inverse of the reader in
shaders_vk/translator/tools/ttpf_mips.py, with streams from the encoder of shims_gdk/tests/vectors/test_bcpack.py."""
import os
import random
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
sys.path[:0] = [os.path.join(ROOT, "shaders_vk", "translator", "tools"), os.path.join(ROOT, "shims_gdk", "tests", "vectors")]
import test_bcpack as enc  # noqa: E402
import tex_headers  # noqa: E402
import ttpf_mips  # noqa: E402

PAGE, ZLIB, BC6H, BC7 = 4096, 8, 6, 7
CODEC = {95: BC6H, 96: BC6H, 98: BC7, 99: BC7}


def stream(rng, codec, size, seen=1536):
    """A packed stream for `size` bytes of blocks. The first `seen` blocks have random contents. Many are predicted from the tables inside
    the console, or from a block that is, and that is what the profile is about."""
    widths, blocks = enc.bcpack.LANE_WIDTHS[codec], size // 16
    lanes = [[0] * (2 * blocks) for _ in widths]
    table = enc.bptc.load_bc7()
    legal = [i for i, rank in enumerate(table["rank_of"]) if rank >= 0 and rank not in table["inferred"] and table["config"][rank][0] < 8]
    for i in range(blocks):
        if i < seen:
            for lane, width in zip(lanes, widths):
                lane[2 * i:2 * i + 2] = rng.randrange(1 << width), rng.randrange(1 << width)
        a, b = divmod(rng.choice(legal), 16) if codec == BC7 else (rng.randrange(14), rng.randrange(32))
        lanes[15][2 * i:2 * i + 2] = (a, b) if i < seen or codec == BC7 else (0, 0)
    return enc.encode_lanes(lanes, codec, q=8)


def plain(rng, size):
    """Blocks as they are in memory: random, none of them of the reserved mode 0."""
    data = bytearray(rng.randbytes(size))
    data[::16] = bytes(b or 1 for b in data[::16])
    return bytes(data)


def texture(width, height, dxgi, mips, mode, chunks, depth=1, dimension=1):
    """One texture: its record without the address, and its chunks (codec, packed bytes, size in memory)."""
    layout = {1: lambda: ttpf_mips.surface_layout(width, height, dxgi, mips, ttpf_mips.tile_bytes(mode)) if depth == 1 else
              tex_headers.array_layout_for_dxgi(width, height, depth, dxgi, mips),
              2: lambda: tex_headers.cubemap_layout_for_dxgi(width, height, dxgi, mips)}[dimension]()
    if sum(c[2] for c in chunks) != layout["size"]:
        raise ValueError("the chunks have %d bytes, the texture %d" % (sum(c[2] for c in chunks), layout["size"]))
    words = (width - 1 | height - 1 << 14 | mips << 28, dxgi << 3 | depth - 1 << 10 | dimension << 21 | mode << 23)
    return words, chunks


def pool(textures):
    """The file of these textures."""
    records, chunks = b"", []
    head = 16 + len(textures) * (16 + 32)
    base = first = -(-head // PAGE) * PAGE
    for (a, b), parts in textures:
        records += struct.pack("<4I", a, b, base // PAGE, 0)
        for codec, packed, size in parts:
            chunks.append((base, codec, packed))
            base += size
    count = len(chunks) + 2
    etpf = -(-(24 + (count - 1) * 8) // 256) * 256
    start, table, data = etpf + first, [], bytearray()
    for virtual, codec, packed in chunks:
        pad = -len(packed) % 256
        table.append(start // 256 | codec << 26 | virtual // PAGE << 30 | pad << 52)
        data += packed + bytes(pad)
        start += len(packed) + pad
    table.append(start // 256 | base // PAGE << 30)
    out = struct.pack("<4sIQII", b"RDS5", count, 22 << 56 | base, (count + 31) // 32, 0) + struct.pack("<%dQ" % len(table), *table)
    out += bytes(etpf - len(out)) + struct.pack("<4s3I", b"ETPF", ttpf_mips.ETPF_VERSION, len(textures), len(records)) + records
    return out + bytes(etpf + first - len(out)) + bytes(data)


def samples(rng):
    """Every kind of texture that the profile's tool learns from, and two it leaves alone."""
    raw = lambda size: (0, plain(rng, size), size)
    deflated = lambda size: (ZLIB, zlib.compress(plain(rng, size // 4) * 4), size)
    packed = lambda codec, size: (codec, stream(rng, codec, size), size)
    face = lambda: [deflated(PAGE), packed(BC6H, PAGE)]
    slices = packed(BC7, 16 * PAGE)
    return [
        texture(64, 64, 98, 7, 2, [raw(PAGE), packed(BC7, PAGE)]),                                         # beside a smaller mip that is not packed
        texture(256, 256, 98, 9, 2, [packed(BC7, 6 * PAGE), raw(16 * PAGE)]),                              # and beside a larger one
        texture(256, 256, 95, 9, 2, [packed(BC6H, 6 * PAGE), deflated(16 * PAGE)]),
        texture(64, 64, 95, 7, 2, [deflated(PAGE), packed(BC6H, PAGE)]),
        texture(64, 64, 99, 7, 2, [packed(BC7, 2 * PAGE)]),                                                # packed as a whole
        texture(64, 64, 96, 7, 2, [packed(BC6H, 2 * PAGE)]),
        texture(256, 256, 98, 9, 1, [raw(16 * PAGE)] * 2 + [slices] * 2, depth=2),                         # an array
        texture(64, 64, 95, 7, 18, [c for _ in range(6) for c in face()], depth=6, dimension=2),           # a cube map
        texture(64, 64, 28, 1, 2, [raw(4 * PAGE)]),
        texture(64, 64, 71, 1, 2, [raw(PAGE)]),
    ]


def write(folder, seed=59):
    """Puts pools where the game has them: two in data/ttdb, one in a pack."""
    for i, place in enumerate((("data", "ttdb", "a.ttpf"), ("data", "ttdb", "deeper", "b.ttpf"), ("pack", "one", "data", "ttdb", "c.ttpf"))):
        path = os.path.join(folder, *place)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(pool(samples(random.Random(seed + i))))


if __name__ == "__main__":
    write(sys.argv[1])
