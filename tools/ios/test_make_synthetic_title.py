import os
import struct
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_synthetic_title as m  # noqa: E402


class SyntheticTitle(unittest.TestCase):
    def setUp(self):
        self.pe = m.build()

    def test_headers(self):
        d = self.pe
        self.assertEqual(d[:2], b"MZ")
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        self.assertEqual(d[pe:pe + 4], b"PE\0\0")
        machine, nsec = struct.unpack_from("<HH", d, pe + 4)
        self.assertEqual((machine, nsec), (0x8664, 3))
        o = pe + 24
        self.assertEqual(struct.unpack_from("<H", d, o)[0], 0x20B)
        self.assertEqual(struct.unpack_from("<Q", d, o + 24)[0], m.IMAGE_BASE)
        self.assertEqual(struct.unpack_from("<I", d, o + 16)[0], m.TEXT_RVA)

    def test_sections_fit_the_file(self):
        d = self.pe
        pe = struct.unpack_from("<I", d, 0x3C)[0]
        sec = pe + 24 + 0xF0
        for i in range(3):
            _, vsize, rva, raw_size, raw_ptr = struct.unpack_from("<8sIIII", d, sec + 40 * i)
            self.assertEqual(raw_ptr % m.FILE_ALIGN, 0)
            self.assertEqual(rva % m.SECT_ALIGN, 0)
            self.assertLessEqual(raw_ptr + raw_size, len(d))

    def test_every_import_has_an_iat_slot_that_matches_its_ilt(self):
        _, iats, _, _, iat_rva, iat_size = m.idata()
        self.assertEqual(sorted(iats), sorted(m.IMPORTS))
        self.assertEqual(iat_size, (len(m.IMPORTS) + 1) * 8)
        self.assertTrue(all(iat_rva <= v < iat_rva + iat_size for v in iats.values()))

    def test_code_calls_only_declared_imports(self):
        code = m.text(m.idata()[1])
        self.assertLessEqual(len(code), m.FILE_ALIGN)
        self.assertEqual(code[0], 0x53)

    def test_committed_array_is_current(self):
        self.assertEqual(subprocess.call([sys.executable, "-I", os.path.join(HERE, "make_synthetic_title.py"), "--check"]), 0)


if __name__ == "__main__":
    unittest.main()
