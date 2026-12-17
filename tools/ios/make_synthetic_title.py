#!/usr/bin/env python3
"""Builds a tiny x86-64 PE32+ executable that stands in for the title in end-to-end tests.

It is NOT a game and contains no game data: a few hand-assembled instructions that call five KERNEL32 imports and report
which step failed through ExitProcess (0 = every step passed). The Simulator test host/src/ios_synth_title_test.cpp writes it
to a temporary package directory and starts the engine on it, so the whole path app door -> loader -> import binding -> shims
-> FEXCore -> Win64 shim thunks -> ExitProcess runs for real.

    make_synthetic_title.py                     writes host/src/ios_synth_title.inc (a C array)
    make_synthetic_title.py --exe out.exe       writes the executable itself
    make_synthetic_title.py --check             fails if the committed .inc is stale
"""
import argparse
import os
import struct
import sys

IMAGE_BASE = 0x150000000
TEXT_RVA, IDATA_RVA, RELOC_RVA = 0x1000, 0x2000, 0x3000
FILE_ALIGN, SECT_ALIGN = 0x200, 0x1000
IMPORTS = ["GetCurrentProcessId", "VirtualAlloc", "VirtualFree", "GetTickCount64", "ExitProcess"]
DLL = "KERNEL32.dll"


def idata():
    """Returns (bytes, {name: iat_rva}, import_dir_rva, import_dir_size, iat_rva, iat_size)."""
    n = len(IMPORTS)
    desc = 0x00
    ilt = 0x30
    iat = ilt + (n + 1) * 8
    dll = iat + (n + 1) * 8
    names = dll + ((len(DLL) + 1 + 1) & ~1)
    buf = bytearray(0x200)
    hint_rvas = []
    off = names
    for i, name in enumerate(IMPORTS):
        hint_rvas.append(IDATA_RVA + off)
        struct.pack_into("<H", buf, off, i)
        buf[off + 2:off + 2 + len(name)] = name.encode()
        off += (2 + len(name) + 1 + 1) & ~1
    assert off <= len(buf)
    for i, r in enumerate(hint_rvas):
        struct.pack_into("<Q", buf, ilt + 8 * i, r)
        struct.pack_into("<Q", buf, iat + 8 * i, r)
    buf[dll:dll + len(DLL)] = DLL.encode()
    struct.pack_into("<IIIII", buf, desc, IDATA_RVA + ilt, 0, 0, IDATA_RVA + dll, IDATA_RVA + iat)
    iats = {name: IDATA_RVA + iat + 8 * i for i, name in enumerate(IMPORTS)}
    return bytes(buf), iats, IDATA_RVA + desc, 40, IDATA_RVA + iat, (n + 1) * 8


class Asm:
    def __init__(self, iats):
        self.b = bytearray()
        self.iats = iats
        self.fixups = []  # (offset of rel32, label)
        self.labels = {}

    def raw(self, *bs):
        self.b += bytes(bs)

    def call_imp(self, name):
        self.raw(0xFF, 0x15)
        end = len(self.b) + 4
        self.b += struct.pack("<i", self.iats[name] - (TEXT_RVA + end))

    def jcc(self, op, label):  # 0F 8x rel32
        self.raw(0x0F, op)
        self.fixups.append((len(self.b), label))
        self.b += b"\0\0\0\0"

    def label(self, name):
        self.labels[name] = len(self.b)

    def finish(self):
        for at, label in self.fixups:
            struct.pack_into("<i", self.b, at, self.labels[label] - (at + 4))
        return bytes(self.b)


def text(iats):
    a = Asm(iats)
    a.raw(0x53)                          # push rbx
    a.raw(0x48, 0x83, 0xEC, 0x30)        # sub rsp, 0x30
    # 1: GetCurrentProcessId() != 0
    a.call_imp("GetCurrentProcessId")
    a.raw(0xBB, 1, 0, 0, 0)              # mov ebx, 1
    a.raw(0x85, 0xC0)                    # test eax, eax
    a.jcc(0x84, "fail")                  # jz
    # 2: GetTickCount64 never goes backwards
    a.call_imp("GetTickCount64")
    a.raw(0x48, 0x89, 0x44, 0x24, 0x28)  # mov [rsp+0x28], rax
    a.raw(0xBB, 2, 0, 0, 0)
    a.call_imp("GetTickCount64")
    a.raw(0x48, 0x3B, 0x44, 0x24, 0x28)  # cmp rax, [rsp+0x28]
    a.jcc(0x82, "fail")                  # jb
    # 3: VirtualAlloc(NULL, 0x10000, MEM_COMMIT|MEM_RESERVE, PAGE_READWRITE)
    a.raw(0x31, 0xC9)                    # xor ecx, ecx
    a.raw(0xBA, 0x00, 0x00, 0x01, 0x00)  # mov edx, 0x10000
    a.raw(0x41, 0xB8, 0x00, 0x30, 0x00, 0x00)  # mov r8d, 0x3000
    a.raw(0x41, 0xB9, 0x04, 0x00, 0x00, 0x00)  # mov r9d, 4
    a.call_imp("VirtualAlloc")
    a.raw(0xBB, 3, 0, 0, 0)
    a.raw(0x48, 0x85, 0xC0)              # test rax, rax
    a.jcc(0x84, "fail")
    a.raw(0x48, 0x89, 0x44, 0x24, 0x28)  # mov [rsp+0x28], rax
    # 4: the first qword of the region stores and loads back
    a.raw(0x48, 0xB9) ; a.b += struct.pack("<Q", 0x1122334455667788)  # mov rcx, imm64
    a.raw(0x48, 0x89, 0x08)              # mov [rax], rcx
    a.raw(0x48, 0x8B, 0x54, 0x24, 0x28)  # mov rdx, [rsp+0x28]
    a.raw(0x48, 0x8B, 0x02)              # mov rax, [rdx]
    a.raw(0xBB, 4, 0, 0, 0)
    a.raw(0x48, 0x39, 0xC8)              # cmp rax, rcx
    a.jcc(0x85, "fail")                  # jne
    # 5: so does the last qword (the allocation really is 64 KiB)
    a.raw(0x48, 0x89, 0x8A, 0xF8, 0xFF, 0x00, 0x00)  # mov [rdx+0xFFF8], rcx
    a.raw(0x48, 0x8B, 0x82, 0xF8, 0xFF, 0x00, 0x00)  # mov rax, [rdx+0xFFF8]
    a.raw(0xBB, 5, 0, 0, 0)
    a.raw(0x48, 0x39, 0xC8)
    a.jcc(0x85, "fail")
    # 6: VirtualFree(p, 0, MEM_RELEASE) succeeds
    a.raw(0x48, 0x89, 0xD1)              # mov rcx, rdx
    a.raw(0x31, 0xD2)                    # xor edx, edx
    a.raw(0x41, 0xB8, 0x00, 0x80, 0x00, 0x00)  # mov r8d, 0x8000
    a.call_imp("VirtualFree")
    a.raw(0xBB, 6, 0, 0, 0)
    a.raw(0x85, 0xC0)
    a.jcc(0x84, "fail")
    # 7: an integer loop (sum 1..100000 == 5000050000) so the JIT compiles a hot block
    a.raw(0x31, 0xC0)                    # xor eax, eax
    a.raw(0xB9, 0xA0, 0x86, 0x01, 0x00)  # mov ecx, 100000
    a.label("loop")
    a.raw(0x48, 0x01, 0xC8)              # add rax, rcx
    a.raw(0xFF, 0xC9)                    # dec ecx
    a.jcc(0x85, "loop")                  # jnz loop
    a.raw(0x48, 0xBA) ; a.b += struct.pack("<Q", 5000050000)  # mov rdx, imm64
    a.raw(0xBB, 7, 0, 0, 0)
    a.raw(0x48, 0x39, 0xD0)              # cmp rax, rdx
    a.jcc(0x85, "fail")
    a.raw(0x31, 0xC9)                    # xor ecx, ecx
    a.call_imp("ExitProcess")
    a.label("fail")
    a.raw(0x89, 0xD9)                    # mov ecx, ebx
    a.call_imp("ExitProcess")
    a.raw(0xCC)
    return a.finish()


def build():
    id_bytes, iats, imp_dir, imp_size, iat_rva, iat_size = idata()
    code = text(iats)
    assert len(code) <= FILE_ALIGN
    hdr_size = FILE_ALIGN
    text_raw = hdr_size
    idata_raw = text_raw + FILE_ALIGN
    reloc_raw = idata_raw + len(id_bytes)
    reloc = struct.pack("<IIHH", TEXT_RVA, 12, 0, 0)  # one block with two padding (ABSOLUTE) entries: nothing to patch
    f = bytearray(reloc_raw + FILE_ALIGN)
    # DOS header
    f[0:2] = b"MZ"
    struct.pack_into("<I", f, 0x3C, 0x40)
    # PE signature + COFF
    pe = 0x40
    f[pe:pe + 4] = b"PE\0\0"
    opt_size = 0xF0
    struct.pack_into("<HHIIIHH", f, pe + 4, 0x8664, 3, 0, 0, 0, opt_size, 0x0022)  # EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
    o = pe + 24
    struct.pack_into("<HBBIII", f, o, 0x20B, 14, 0, FILE_ALIGN, FILE_ALIGN, 0)
    struct.pack_into("<I", f, o + 16, TEXT_RVA)          # AddressOfEntryPoint
    struct.pack_into("<I", f, o + 20, TEXT_RVA)          # BaseOfCode
    struct.pack_into("<Q", f, o + 24, IMAGE_BASE)
    struct.pack_into("<II", f, o + 32, SECT_ALIGN, FILE_ALIGN)
    struct.pack_into("<HHHHHH", f, o + 40, 6, 0, 0, 0, 6, 0)
    size_of_image = RELOC_RVA + SECT_ALIGN
    struct.pack_into("<IIIHH", f, o + 56, size_of_image, hdr_size, 0, 3, 0x8160)  # console; DYNAMIC_BASE | HIGH_ENTROPY_VA | NX_COMPAT | TERMINAL_SERVER_AWARE
    struct.pack_into("<QQQQ", f, o + 72, 0x100000, 0x1000, 0x100000, 0x1000)
    struct.pack_into("<II", f, o + 104, 0, 16)           # LoaderFlags, NumberOfRvaAndSizes
    dd = o + 112
    struct.pack_into("<II", f, dd + 8, imp_dir, imp_size)      # import directory (index 1)
    struct.pack_into("<II", f, dd + 12 * 8, iat_rva, iat_size)  # IAT (index 12)
    struct.pack_into("<II", f, dd + 5 * 8, RELOC_RVA, len(reloc))  # base relocation directory (index 5)
    sec = o + opt_size
    def section(i, name, vsize, rva, raw_size, raw_ptr, flags):
        struct.pack_into("<8sIIIIIIHHI", f, sec + 40 * i, name, vsize, rva, raw_size, raw_ptr, 0, 0, 0, 0, flags)
    section(0, b".text", len(code), TEXT_RVA, FILE_ALIGN, text_raw, 0x60000020)
    section(1, b".idata", len(id_bytes), IDATA_RVA, len(id_bytes), idata_raw, 0xC0000040)
    section(2, b".reloc", len(reloc), RELOC_RVA, FILE_ALIGN, reloc_raw, 0x42000040)
    f[text_raw:text_raw + len(code)] = code
    f[reloc_raw:reloc_raw + len(reloc)] = reloc
    f[idata_raw:idata_raw + len(id_bytes)] = id_bytes
    return bytes(f)


def c_array(data):
    lines = ["// Generated by tools/ios/make_synthetic_title.py: do not edit. A tiny PE32+ test executable, not a game.",
             "static const unsigned char kSyntheticTitle[] = {"]
    for i in range(0, len(data), 16):
        lines.append("    " + ", ".join("0x%02x" % b for b in data[i:i + 16]) + ",")
    lines.append("};")
    return "\n".join(lines) + "\n"


def main():
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    inc = os.path.join(root, "host", "src", "ios_synth_title.inc")
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe")
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args()
    data = build()
    if args.exe:
        with open(args.exe, "wb") as fh:
            fh.write(data)
        return 0
    text_ = c_array(data)
    if args.check:
        have = open(inc).read() if os.path.exists(inc) else ""
        if have != text_:
            print("host/src/ios_synth_title.inc is stale: run tools/ios/make_synthetic_title.py", file=sys.stderr)
            return 1
        return 0
    with open(inc, "w") as fh:
        fh.write(text_)
    return 0


if __name__ == "__main__":
    sys.exit(main())
