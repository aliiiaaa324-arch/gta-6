"""check_frames.py on pictures made here: the frame each scene should give passes, and frames that are wrong in one way do not."""
import math
import os
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import check_frames as c  # noqa: E402

W, H = 1280, 720


def png(pixels):
    raw = b"".join(b"\0" + bytes(row) for row in pixels)
    chunk = lambda kind, body: struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 1)) + \
        chunk(b"IEND", b"")


def frame(parts, upside_down=False, mirrored_text=False, number=0):
    """The picture of a scene, drawn the plain way."""
    rows = []
    for y in range(H):
        up = y / (H - 1) if upside_down else 1 - y / (H - 1)
        colour = [int(255 * (a + (b - a) * up)) for a, b in zip((0.02, 0.05, 0.16), (0.30, 0.10, 0.34))]
        rows.append(bytearray(bytes(colour + [255]) * W) if parts else bytearray(bytes((204, 26, 26, 255)) * W))

    def box(x0, y0, x1, y1, colour):
        for y in range(y0, y1):
            rows[y][4 * x0:4 * x1] = bytes(tuple(colour) + (255,)) * (x1 - x0)

    if "s" in parts:
        for y in range(385, 715, 5):
            for x in range(0, 1270, 10):
                box(x, y, x + 8, y + 4, c.DOTS[(x // 10 + y // 5) % 8])
        for i in range(3):
            box(890 + 40 * i, 80 + 30 * (i % 2), 900 + 40 * i, 90 + 30 * (i % 2), [240 if k == i else 30 for k in range(3)])
        box(1064, 24, 1256, 216, (255, 255, 255))
        for x in range(1068, 1252, 4):
            for y in range(28, 212, 4):
                box(x, y, x + 4, y + 4, (x % 256, y % 256, (x + y) % 256))
    if "n" in parts:
        box(600, 190, 680, 260, (240, 30, 30))
        box(450, 480, 520, 560, (30, 240, 30))
        box(760, 480, 830, 560, (30, 30, 240))
    if "t" in parts:
        box(24, 24, 792, 216, (20, 10, 25))
        text, glyphs = "POCKET VI - FRAME TEST", c.font()
        for i, letter in enumerate(text):
            for column in range(5):
                for row in range(7):
                    if glyphs[letter][column] >> row & 1:
                        x, y = 24 + 3 * (8 + 6 * i + (4 - column if mirrored_text else column)), 24 + 3 * (6 + row)
                        box(x, y, x + 3, y + 3, (255, 255, 255))
    if "c" in parts:
        box(960, 403, 1248, 691, (255, 255, 255))
        for x in range(970, 1238, 4):
            for y in range(413, 681, 4):
                box(x, y, x + 4, y + 4, (x % 256, y % 256, (x + y) % 256))
    if "l" in parts:
        for i, colour in enumerate(c.LEVELS):
            box(64 + 304 * i, 234, 304 + 304 * i, 486, colour)
        box(512, 522, 768, 702, c.LEVELS[1])
    if "j" in parts or "u" in parts:
        for i in range(8):
            look = c.burst_look(i, number) if "u" in parts else i
            x, y = (math.ceil(v - 0.5) for v in c.tile_place(i, number))
            box(x, y, x + 96, y + 96, (255, 255, 255))
            box(x + 3, y + 3, x + 93, y + 93, tuple(0xC0 if look >> bit & 1 else 0x30 for bit in range(3)))
    return png(rows)


class CheckFrames(unittest.TestCase):
    def failed(self, scene, data, number=0):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "present_000001.png")
            with open(path, "wb") as f:
                f.write(data)
            return [text for text, ok in c.checks(c.Picture(path), c.SCENES[scene], number) if not ok]

    def test_the_right_frame_of_every_scene_passes(self):
        for scene, parts in c.SCENES.items():
            self.assertEqual(self.failed(scene, frame(parts)), [], scene)

    def test_a_missing_part_is_found(self):
        everything = c.SCENES["all"]
        for part in "ntcj":
            self.assertEqual(len(self.failed("all", frame(everything.replace(part, "")))), 1, part)
        self.assertEqual(len(self.failed("load", frame("t"))), 3)  # the sea, the triangle, the picture of the compute pass

    def test_a_black_frame_fails_everywhere(self):
        black = png([bytearray(bytes((0, 0, 0, 255)) * W)] * H)
        for scene in c.SCENES:
            self.assertTrue(self.failed(scene, black), scene)

    def test_a_frame_shown_late_is_found(self):
        for number in (1, 9, 32, 40, 63, 90):
            self.assertEqual(self.failed("threads", frame("bcj", number=number), number), [], number)
            self.assertEqual(len(self.failed("threads", frame("bcj", number=number - 1), number)), 1, number)

    def test_a_tile_with_what_an_older_frame_had_is_found(self):
        looks = c.burst_look
        for number in (2, 9, 16, 33):
            self.assertEqual(self.failed("burst", frame("bu", number=number), number), [], number)
            c.burst_look = lambda i, n: looks(i, n - 2 if i == 5 else n)  # the sixth tile as the frame before the last had it
            stale = frame("bu", number=number)
            c.burst_look = looks
            self.assertEqual([t.split("wrong: ")[1] for t in self.failed("burst", stale, number)], ["6)"], number)

    def test_orientation(self):
        self.assertTrue(self.failed("draw", frame("b", upside_down=True)))
        self.assertTrue(self.failed("texture", frame("bt", mirrored_text=True)))


if __name__ == "__main__":
    unittest.main()
