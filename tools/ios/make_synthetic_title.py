#!/usr/bin/env python3
"""Builds a tiny x86-64 PE32+ executable that stands in for the title in end-to-end tests.

It is NOT a game and contains no game data: a few hand-assembled instructions that call seven KERNEL32 imports (memory, time,
RaiseException, RtlUnwindEx), take a software exception and a hardware access violation through .pdata/UNWIND_INFO and a
language handler, call one D3D12 export (D3D12SerializeRootSignature) and use the ID3DBlob it returns through its vtable (the proxy
the arm64 engine hands a guest, include/gta6rt/com_proxy.hpp), and report which step failed through ExitProcess (0 = every step
passed). The Simulator test host/src/ios_synth_title_test.cpp writes it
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
TEXT_RVA, IDATA_RVA, RELOC_RVA, PDATA_RVA = 0x1000, 0x2000, 0x3000, 0x4000
FILE_ALIGN, SECT_ALIGN = 0x200, 0x1000
IMPORTS = ["GetCurrentProcessId", "VirtualAlloc", "VirtualFree", "GetTickCount64", "ExitProcess", "RaiseException", "RtlUnwindEx"]
DLL = "KERNEL32.dll"
D3D_IMPORTS = ["D3D12SerializeRootSignature"]
D3D_DLL = "d3d12_xs.dll"
MODULES = [(DLL, IMPORTS), (D3D_DLL, D3D_IMPORTS)]
ALL_IMPORTS = [n for _, names in MODULES for n in names]


def idata():
    """Returns (bytes, {name: iat_rva}, import_dir_rva, import_dir_size, iat_rva, iat_size). One descriptor per module of MODULES, then
    a null one; the IATs of the modules follow one another so that one IAT directory covers them all."""
    ndesc = len(MODULES) + 1
    off = ndesc * 20
    ilt_off, iat_off = [], []
    for _, names in MODULES:
        ilt_off.append(off)
        off += (len(names) + 1) * 8
    iat_start = off
    for _, names in MODULES:
        iat_off.append(off)
        off += (len(names) + 1) * 8
    iat_end = off
    dll_off = []
    for dll, _ in MODULES:
        dll_off.append(off)
        off += (len(dll) + 1 + 1) & ~1
    buf = bytearray(0x300)
    iats = {}
    for m_, (dll, names) in enumerate(MODULES):
        hint_rvas = []
        for i, name in enumerate(names):
            hint_rvas.append(IDATA_RVA + off)
            struct.pack_into("<H", buf, off, i)
            buf[off + 2:off + 2 + len(name)] = name.encode()
            off += (2 + len(name) + 1 + 1) & ~1
            assert off <= len(buf)
        for i, r in enumerate(hint_rvas):
            struct.pack_into("<Q", buf, ilt_off[m_] + 8 * i, r)
            struct.pack_into("<Q", buf, iat_off[m_] + 8 * i, r)
            iats[names[i]] = IDATA_RVA + iat_off[m_] + 8 * i
        buf[dll_off[m_]:dll_off[m_] + len(dll)] = dll.encode()
        struct.pack_into("<IIIII", buf, 20 * m_, IDATA_RVA + ilt_off[m_], 0, 0, IDATA_RVA + dll_off[m_], IDATA_RVA + iat_off[m_])
    return bytes(buf), iats, IDATA_RVA, 20 * ndesc, IDATA_RVA + iat_start, iat_end - iat_start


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

    def call_rel(self, label):
        self.raw(0xE8)
        self.fixups.append((len(self.b), label))
        self.b += b"\0\0\0\0"

    def align16(self):
        while len(self.b) % 16:
            self.b.append(0xCC)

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
    # 8: RaiseException(0xE0000001) in catch_fn is caught by the language handler, which unwinds to the landing pad (rax = 0x55)
    a.call_rel("catch_fn")
    a.raw(0xBB, 8, 0, 0, 0)
    a.raw(0x3D, 0x55, 0, 0, 0)           # cmp eax, 0x55
    a.jcc(0x85, "fail")
    # 9: a hardware access violation (write to address 0x10) in fault_fn is caught the same way
    a.call_rel("fault_fn")
    a.raw(0xBB, 9, 0, 0, 0)
    a.raw(0x3D, 0x55, 0, 0, 0)
    a.jcc(0x85, "fail")
    # 10-13: a D3D12 export and the COM object it returns (com_fn answers 0, or the number of the step that failed)
    a.call_rel("com_fn")
    a.raw(0x89, 0xC3)                    # mov ebx, eax
    a.raw(0x85, 0xC0)                    # test eax, eax
    a.jcc(0x85, "fail")
    a.raw(0x31, 0xC9)                    # xor ecx, ecx
    a.call_imp("ExitProcess")
    a.label("fail")
    a.raw(0x89, 0xD9)                    # mov ecx, ebx
    a.call_imp("ExitProcess")
    a.raw(0xCC)
    # The D3D12 steps. D3D12SerializeRootSignature writes an ID3DBlob* the guest can only call through a vtable of guest-callable
    # thunks (on arm64 the host's own vtable is code the translated guest cannot run). Frame: shadow space at +0, the (zeroed)
    # D3D12_ROOT_SIGNATURE_DESC at +0x20 (40 bytes), the blob at +0x48, the error blob at +0x50, a saved pointer at +0x58.
    a.align16()
    a.label("com_fn")
    a.raw(0x53)                          # push rbx
    a.raw(0x48, 0x83, 0xEC, 0x60)        # sub rsp, 0x60
    a.raw(0x31, 0xC0)                    # xor eax, eax
    for off in (0x20, 0x28, 0x30, 0x38, 0x40, 0x48, 0x50):
        a.raw(0x48, 0x89, 0x44, 0x24, off)  # mov [rsp+off], rax
    # 10: D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1_0, &blob, &error) returns S_OK
    a.raw(0x48, 0x8D, 0x4C, 0x24, 0x20)  # lea rcx, [rsp+0x20]
    a.raw(0xBA, 1, 0, 0, 0)              # mov edx, 1
    a.raw(0x4C, 0x8D, 0x44, 0x24, 0x48)  # lea r8, [rsp+0x48]
    a.raw(0x4C, 0x8D, 0x4C, 0x24, 0x50)  # lea r9, [rsp+0x50]
    a.call_imp("D3D12SerializeRootSignature")
    a.raw(0xBB, 10, 0, 0, 0)
    a.raw(0x85, 0xC0)                    # test eax, eax
    a.jcc(0x85, "com_fail")
    # 11: GetBufferPointer() (vtable slot 3) of the returned blob answers a buffer that starts with "DXBC"
    a.raw(0xBB, 11, 0, 0, 0)
    a.raw(0x48, 0x8B, 0x4C, 0x24, 0x48)  # mov rcx, [rsp+0x48]
    a.raw(0x48, 0x85, 0xC9)              # test rcx, rcx
    a.jcc(0x84, "com_fail")
    a.raw(0x48, 0x8B, 0x01)              # mov rax, [rcx]        the vtable
    a.raw(0xFF, 0x50, 0x18)              # call [rax+0x18]       GetBufferPointer
    a.raw(0x48, 0x89, 0xC2)              # mov rdx, rax
    a.raw(0x48, 0x85, 0xD2)              # test rdx, rdx
    a.jcc(0x84, "com_fail")
    a.raw(0x81, 0x3A, 0x44, 0x58, 0x42, 0x43)  # cmp dword [rdx], 'DXBC'
    a.jcc(0x85, "com_fail")
    a.raw(0x48, 0x89, 0x54, 0x24, 0x58)  # mov [rsp+0x58], rdx
    # 12: GetBufferSize() (slot 4) equals the container's own size field (dword at +24)
    a.raw(0xBB, 12, 0, 0, 0)
    a.raw(0x48, 0x8B, 0x4C, 0x24, 0x48)  # mov rcx, [rsp+0x48]
    a.raw(0x48, 0x8B, 0x01)              # mov rax, [rcx]
    a.raw(0xFF, 0x50, 0x20)              # call [rax+0x20]       GetBufferSize
    a.raw(0x48, 0x8B, 0x54, 0x24, 0x58)  # mov rdx, [rsp+0x58]
    a.raw(0x8B, 0x4A, 0x18)              # mov ecx, [rdx+0x18]
    a.raw(0x48, 0x39, 0xC8)              # cmp rax, rcx
    a.jcc(0x85, "com_fail")
    # 13: Release() (slot 2) of the only reference answers 0
    a.raw(0xBB, 13, 0, 0, 0)
    a.raw(0x48, 0x8B, 0x4C, 0x24, 0x48)  # mov rcx, [rsp+0x48]
    a.raw(0x48, 0x8B, 0x01)              # mov rax, [rcx]
    a.raw(0xFF, 0x50, 0x10)              # call [rax+0x10]       Release
    a.raw(0x85, 0xC0)                    # test eax, eax
    a.jcc(0x85, "com_fail")
    a.raw(0x31, 0xC0)                    # xor eax, eax
    a.raw(0xEB, 0x02)                    # jmp +2 (over "mov eax, ebx")
    a.label("com_fail")
    a.raw(0x89, 0xD8)                    # mov eax, ebx
    a.raw(0x48, 0x83, 0xC4, 0x60)        # add rsp, 0x60
    a.raw(0x5B)                          # pop rbx
    a.raw(0xC3)
    # The language handler shared by catch_fn and fault_fn. Handler data: the landing pad's RVA (dword).
    a.align16()
    a.label("handler")
    a.raw(0x48, 0x83, 0xEC, 0x38)        # sub rsp, 0x38
    a.raw(0xF7, 0x41, 0x04, 0x06, 0, 0, 0)  # test dword [rcx+4], 6   (EXCEPTION_UNWINDING | EXCEPTION_EXIT_UNWIND)
    a.jcc(0x85, "handler_ret")
    a.raw(0x4D, 0x8B, 0x51, 0x38)        # mov r10, [r9+0x38]      HandlerData
    a.raw(0x41, 0x8B, 0x02)              # mov eax, [r10]          landing RVA
    a.raw(0x49, 0x03, 0x41, 0x08)        # add rax, [r9+8]         + ImageBase
    a.raw(0x4D, 0x8B, 0x59, 0x28)        # mov r11, [r9+0x28]      ContextRecord
    a.raw(0x4C, 0x89, 0x5C, 0x24, 0x20)  # mov [rsp+0x20], r11
    a.raw(0x4D, 0x8B, 0x59, 0x40)        # mov r11, [r9+0x40]      HistoryTable
    a.raw(0x4C, 0x89, 0x5C, 0x24, 0x28)  # mov [rsp+0x28], r11
    a.raw(0x49, 0x89, 0xC8)              # mov r8, rcx             ExceptionRecord
    a.raw(0x48, 0x89, 0xD1)              # mov rcx, rdx            TargetFrame = EstablisherFrame
    a.raw(0x48, 0x89, 0xC2)              # mov rdx, rax            TargetIp
    a.raw(0x41, 0xB9, 0x55, 0, 0, 0)     # mov r9d, 0x55           ReturnValue
    a.call_imp("RtlUnwindEx")
    a.label("handler_ret")
    a.raw(0xB8, 1, 0, 0, 0)              # mov eax, 1  (ExceptionContinueSearch)
    a.raw(0x48, 0x83, 0xC4, 0x38)        # add rsp, 0x38
    a.raw(0xC3)
    a.label("handler_end")
    a.align16()
    a.label("catch_fn")
    a.raw(0x48, 0x83, 0xEC, 0x38)        # sub rsp, 0x38
    a.raw(0xB9, 0x01, 0x00, 0x00, 0xE0)  # mov ecx, 0xE0000001
    a.raw(0x31, 0xD2)                    # xor edx, edx
    a.raw(0x45, 0x31, 0xC0)              # xor r8d, r8d
    a.raw(0x45, 0x31, 0xC9)              # xor r9d, r9d
    a.call_imp("RaiseException")
    a.raw(0xB8, 1, 0, 0, 0)              # not caught: return 1
    a.raw(0x48, 0x83, 0xC4, 0x38)
    a.raw(0xC3)
    a.label("catch_land")
    a.raw(0x48, 0x83, 0xC4, 0x38)        # add rsp, 0x38; ret  (rax = 0x55 from RtlUnwindEx)
    a.raw(0xC3)
    a.label("catch_end")
    a.align16()
    a.label("fault_fn")
    a.raw(0x48, 0x83, 0xEC, 0x38)
    a.raw(0xB8, 0x10, 0, 0, 0)           # mov eax, 0x10
    a.raw(0x48, 0xC7, 0x00, 1, 0, 0, 0)  # mov qword [rax], 1     access violation
    a.raw(0xB8, 1, 0, 0, 0)
    a.raw(0x48, 0x83, 0xC4, 0x38)
    a.raw(0xC3)
    a.label("fault_land")
    a.raw(0x48, 0x83, 0xC4, 0x38)
    a.raw(0xC3)
    a.label("fault_end")
    code = a.finish()
    return code, a.labels


def pdata(labels):
    """.pdata: three RUNTIME_FUNCTIONs and their UNWIND_INFOs (handler: no handler; catch_fn / fault_fn: EHANDLER)."""
    t = lambda name: TEXT_RVA + labels[name]
    ui_handler, ui_catch, ui_fault = PDATA_RVA + 0x30, PDATA_RVA + 0x40, PDATA_RVA + 0x60
    buf = bytearray(0x80)
    funcs = [("handler", "handler_end", ui_handler), ("catch_fn", "catch_end", ui_catch), ("fault_fn", "fault_end", ui_fault)]
    for i, (b, e, u) in enumerate(funcs):
        struct.pack_into("<III", buf, 12 * i, t(b), t(e), u)
    codes = bytes([0x04, 0x62, 0x00, 0x00])  # at prolog offset 4: UWOP_ALLOC_SMALL 0x38 (+ one padding slot)
    buf[0x30:0x38] = bytes([0x01, 0x04, 0x01, 0x00]) + codes[:2] + b"\0\0"
    for off, land in ((0x40, "catch_land"), (0x60, "fault_land")):
        buf[off:off + 8] = bytes([0x09, 0x04, 0x01, 0x00]) + codes
        struct.pack_into("<II", buf, off + 8, t("handler"), t(land))
    return bytes(buf), PDATA_RVA, 12 * len(funcs)


def align(n, a):
    return (n + a - 1) // a * a


def build():
    id_bytes, iats, imp_dir, imp_size, iat_rva, iat_size = idata()
    code, labels = text(iats)
    pd, pd_rva, pd_size = pdata(labels)
    reloc = struct.pack("<IIHH", TEXT_RVA, 12, 0, 0)  # one block with two padding (ABSOLUTE) entries: nothing to patch
    assert len(code) <= SECT_ALIGN  # .text must fit its 4 KiB of address space
    hdr_size = FILE_ALIGN
    # (name, rva, data, characteristics), in address order; raw data follows the headers, file-aligned.
    sections = [(b".text", TEXT_RVA, code, 0x60000020), (b".idata", IDATA_RVA, id_bytes, 0xC0000040),
                (b".reloc", RELOC_RVA, reloc, 0x42000040), (b".pdata", PDATA_RVA, pd, 0x40000040)]
    raw_ptr, raws = hdr_size, []
    for _, _, data, _ in sections:
        raws.append(raw_ptr)
        raw_ptr += align(len(data), FILE_ALIGN)
    f = bytearray(raw_ptr)
    f[0:2] = b"MZ"
    struct.pack_into("<I", f, 0x3C, 0x40)
    pe = 0x40
    f[pe:pe + 4] = b"PE\0\0"
    opt_size = 0xF0
    struct.pack_into("<HHIIIHH", f, pe + 4, 0x8664, len(sections), 0, 0, 0, opt_size, 0x0022)  # EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE
    o = pe + 24
    struct.pack_into("<HBBIII", f, o, 0x20B, 14, 0, FILE_ALIGN, FILE_ALIGN, 0)
    struct.pack_into("<I", f, o + 16, TEXT_RVA)          # AddressOfEntryPoint
    struct.pack_into("<I", f, o + 20, TEXT_RVA)          # BaseOfCode
    struct.pack_into("<Q", f, o + 24, IMAGE_BASE)
    struct.pack_into("<II", f, o + 32, SECT_ALIGN, FILE_ALIGN)
    struct.pack_into("<HHHHHH", f, o + 40, 6, 0, 0, 0, 6, 0)
    size_of_image = PDATA_RVA + SECT_ALIGN
    struct.pack_into("<IIIHH", f, o + 56, size_of_image, hdr_size, 0, 3, 0x8160)  # console; DYNAMIC_BASE | HIGH_ENTROPY_VA | NX_COMPAT | TERMINAL_SERVER_AWARE
    struct.pack_into("<QQQQ", f, o + 72, 0x100000, 0x1000, 0x100000, 0x1000)
    struct.pack_into("<II", f, o + 104, 0, 16)           # LoaderFlags, NumberOfRvaAndSizes
    dd = o + 112
    struct.pack_into("<II", f, dd + 1 * 8, imp_dir, imp_size)    # import directory
    struct.pack_into("<II", f, dd + 3 * 8, pd_rva, pd_size)      # exception directory (.pdata)
    struct.pack_into("<II", f, dd + 5 * 8, RELOC_RVA, len(reloc))  # base relocation directory
    struct.pack_into("<II", f, dd + 12 * 8, iat_rva, iat_size)   # IAT
    sec = o + opt_size
    for i, (name, rva, data, flags) in enumerate(sections):
        struct.pack_into("<8sIIIIIIHHI", f, sec + 40 * i, name, len(data), rva, align(len(data), FILE_ALIGN), raws[i], 0, 0, 0, 0, flags)
        f[raws[i]:raws[i] + len(data)] = data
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
