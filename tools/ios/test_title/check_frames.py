#!/usr/bin/env python3
"""Looks at the frames the engine presented while it ran the test title (title.c): are they the picture the program drew?

  check_frames.py SCENE FOLDER-OF-PNGS     every PNG of the folder (LEONIDA_PRESENT_DUMP) against what the scene must show

Exit status 0: at least one frame, and every check of the last one passed (of every one, for the scene burst). The picture is 1280x720
or any size it was scaled to: the checks read places relative to the size. Only PNGs as the engine writes them (8-bit RGBA, rows without
a filter) are read.
"""
import os
import re
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
SCENES = {"clear": "", "draw": "b", "native": "bn", "texture": "bt", "memory": "bt", "compute": "bc", "threads": "bcj", "burst": "bu",
          "levels": "bl", "all": "bntcj", "load": "ts"}
DOTS = ((58, 28, 130), (104, 36, 160), (160, 44, 160), (214, 58, 140), (246, 88, 110), (255, 128, 84), (255, 176, 92), (255, 226, 160))  # kDots
LEVELS = ((255, 130, 0), (0, 255, 0), (0, 0, 255), (255, 130, 0))  # of the four squares: the largest size, the next, a small one, a copy


class Picture:
    def __init__(self, path):
        with open(path, "rb") as f:
            data = f.read()
        if data[:8] != b"\x89PNG\r\n\x1a\n":
            raise ValueError("no PNG")
        at, rows = 8, b""
        while at < len(data):
            size, kind = struct.unpack_from(">I4s", data, at)
            body = data[at + 8:at + 8 + size]
            if kind == b"IHDR":
                self.w, self.h, depth, colour = struct.unpack_from(">IIBB", body)
                if (depth, colour) != (8, 6):
                    raise ValueError("not 8-bit RGBA")
            elif kind == b"IDAT":
                rows += body
            at += 12 + size
        self.stride = 1 + 4 * self.w
        self.rows = zlib.decompress(rows)
        if len(self.rows) != self.stride * self.h or any(self.rows[y * self.stride] for y in range(self.h)):
            raise ValueError("rows with a filter")

    def at(self, x, y):
        """The colour at a place of the 1280x720 picture the title draws."""
        o = min(int((y + 0.5) * self.h / 720), self.h - 1) * self.stride + 1 + 4 * min(int((x + 0.5) * self.w / 1280), self.w - 1)
        return tuple(self.rows[o:o + 3])


def near(a, b, by):
    return all(abs(x - y) <= by for x, y in zip(a, b))


def font():
    """The title's own letters: {letter: five columns}."""
    with open(os.path.join(HERE, "title.c")) as f:
        text = f.read()
    letters = re.search(r'kLetters\[\] = "([^"]*)"', text).group(1)
    table = re.search(r"kFont\[\]\[5\] = \{(.*?)\n\};", text, re.S).group(1)
    rows = [[int(n, 0) for n in row.split(",")] for row in re.findall(r"\{([^}]*)\}", table)]
    return dict(zip(letters, rows))


def text_matches(p, text, x, y, colour):
    """The share of a line's letter pixels that show as drawn: the text texture lies at (24, 24), three pixels a texel."""
    glyphs, right, total = font(), 0, 0
    for i, letter in enumerate(text):
        for column in range(5):
            for row in range(7):
                got = p.at(24 + 3 * (x + 6 * i + column) + 1, 24 + 3 * (y + row) + 1)
                total += 1
                right += near(got, colour, 60) == bool(glyphs[letter][column] >> row & 1)
    return right / total


def tile_place(i, frame):
    """Where the title puts the tile of job i in a frame: left, top; they are 96 pixels wide and high."""
    turn = (frame + 8 * i) % 64
    return 24 + 108.8 * i, 598.8 - 1.44 * min(turn, 64 - turn)


def burst_look(i, frame):
    """Which of the eight colours the scene burst gives tile i: another one than the frame before the last did."""
    return (i + frame // 2) % 8


def tile_shows(p, i, frame, look):
    """Tile i in a colour and with its white edge, within three quarters of a line of its place: a frame moves it by 1.44 lines."""
    left, top = tile_place(i, frame)
    white = [y for y in range(int(top) - 8, int(top) + 12) if near(p.at(left + 48, y), (255, 255, 255), 40)]
    colour = tuple(0xC0 if look >> bit & 1 else 0x30 for bit in range(3))
    return bool(white) and abs(white[0] - top) <= 0.75 and near(p.at(left + 48, top + 20), colour, 6)


def checks(p, parts, frame):
    out = []
    if not parts:
        colour = p.at(640, 360)
        out.append(("one of the three clear colours", any(near(colour, c, 4) for c in ((204, 26, 26), (26, 153, 26), (26, 26, 230)))))
        out.append(("the same colour everywhere", all(near(p.at(x, y), colour, 2) for x in range(0, 1280, 64) for y in range(0, 720, 48))))
        return out
    top, bottom = p.at(1260, 6), p.at(1260, 714)
    out.append(("the background: violet above, dark blue below", near(top, (76, 26, 86), 8) and ("s" in parts or near(bottom, (5, 13, 41), 8))))
    if "n" in parts or "s" in parts:
        # Three corners a third of a turn apart, 223 pixels from (640, 403), each nearly its own colour; small in the scene load.
        inside = [p.at(x, y) for x in range(884, 1018) for y in range(60, 194)] if "s" in parts else [p.at(x, y) for x in range(420, 861, 4) for y in range(184, 625, 4)]
        out.append(("the triangle of the native pipeline: a red, a green and a blue corner",
                    all(sum(c[i] > 170 and c[(i + 1) % 3] < 110 and c[(i + 2) % 3] < 110 for c in inside) > 25 for i in range(3))))
    if "t" in parts:
        share = text_matches(p, "POCKET VI - FRAME TEST", 8, 6, (255, 255, 255))
        out.append(("the text of the uploaded texture, upright and in place (%d %% of the letter pixels)" % round(100 * share), share > 0.97))
    if "c" in parts or "s" in parts:
        # The compute pass's square, 288 pixels wide at (960, 403) or 192 at (1064, 24), with a white edge.
        x0, y0, wide = (1064, 24, 192) if "s" in parts else (960, 403, 288)
        edge, half = wide // 144, wide // 2  # as many pixels in, where it is white
        edge = [p.at(x0 + edge, y0 + half), p.at(x0 + wide - 1 - edge, y0 + half), p.at(x0 + half, y0 + edge), p.at(x0 + half, y0 + wide - 1 - edge)]
        inner = {p.at(x0 + wide * x // 48, y0 + wide * y // 48) for x in range(3, 45) for y in range(3, 45)}
        # A screen of another size mixes a little of the next line into the edge; no colour of the rings comes near white.
        out.append(("the picture the compute pass wrote, with its white edge", all(near(c, (255, 255, 255), 48) for c in edge) and len(inner) > 60))
    if "s" in parts:
        # Bands of the sea from its horizon to the front: each has dots of more than one colour. Below them a wave can leave nothing.
        bands = [{i for x in range(0, 1280, 2) for y in range(top, top + 55, 3) for i, c in enumerate(DOTS) if near(p.at(x, y), c, 14)} for top in range(385, 660, 55)]
        out.append(("the sea of dots, from far to near (colours in each part: %s)" % " ".join(str(len(b)) for b in bands), all(len(b) > 1 for b in bands) and len(set().union(*bands)) > 5))
    if "l" in parts:
        got = [p.at(184 + 304 * i, 360) for i in range(4)]
        out.append(("a picture read at its sizes, and the piece copied from the largest (%s)" % " ".join("%d,%d,%d" % c for c in got),
                    all(near(a, b, 8) for a, b in zip(got, LEVELS))))
        got = p.at(640, 612)  # the engine may go without the largest size of a texture that no copy names (GTA6RT_METAL_TEXTURE_TRIM)
        out.append(("a picture that came size by size (%d,%d,%d)" % got, any(near(got, c, 8) for c in LEVELS[:2])))
    if "j" in parts or "u" in parts:
        wrong = [str(i + 1) for i in range(8) if not tile_shows(p, i, frame, burst_look(i, frame) if "u" in parts else i)]
        out.append(("the tiles of the eight %s, as frame %d has them%s" % ("submissions" if "u" in parts else "jobs", frame,
                                                                          wrong and " (wrong: %s)" % " ".join(wrong) or ""), not wrong))
    return out


def main():
    scene, folder = sys.argv[1:]
    names = sorted((n for n in os.listdir(folder) if n.endswith(".png")), key=lambda n: os.path.getmtime(os.path.join(folder, n)))
    if not names:
        raise SystemExit("scene %s: no frame was presented" % scene)
    failed = 0
    for name in names if scene == "burst" else names[-1:]:
        p = Picture(os.path.join(folder, name))
        for text, ok in checks(p, SCENES[scene], int(re.search(r"(\d+)\.png$", name).group(1)) - 1):  # the title presents once a frame
            failed += not ok
            print("%s   %s: %s" % ("ok  " if ok else "FAIL", scene, text))
    print("%s: %d frames kept, the last one %dx%d, %d checks failed" % (scene, len(names), p.w, p.h, failed))
    raise SystemExit(1 if failed else 0)


if __name__ == "__main__":
    main()
