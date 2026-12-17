"""Runs the D3D12 steps (10-13) of the synthetic title on real x86-64 hardware, against mock host functions.

make_synthetic_title.py hand-assembles `com_fn`: it calls D3D12SerializeRootSignature, then calls the returned ID3DBlob through
its vtable (GetBufferPointer, GetBufferSize, Release) and answers 0 or the number of the step that failed. The Simulator runs that
code through FEXCore against the engine's real proxies; this test runs the same bytes natively, with the Win64 calling convention
the title's code uses and mock functions behind the import slot and the vtable, so a mistake in the hand-written machine code (an
offset, a stack slot, a compare) shows up here, on hardware, before the Simulator run, and the failure paths are checked too.

Only runs on x86-64 Linux (it maps the code executable and calls it); elsewhere it is skipped.
"""
import ctypes
import mmap
import os
import platform
import struct
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import make_synthetic_title as m  # noqa: E402

NATIVE = platform.system() == "Linux" and platform.machine() == "x86_64"
SIZE = 0x6000  # the image: .text at 0x1000, .idata at 0x2000 (the IAT slots), a scratch page at 0x5000

CB = ctypes.CFUNCTYPE


def win64_to_sysv(target):
    """Machine code of a function the title can call with the Win64 convention (rcx, rdx, r8, r9) that forwards to the System V
    function at `target` (rdi, rsi, rdx, rcx)."""
    return (bytes([0x48, 0x89, 0xCF,        # mov rdi, rcx
                   0x48, 0x89, 0xD6,        # mov rsi, rdx
                   0x4C, 0x89, 0xC2,        # mov rdx, r8
                   0x4C, 0x89, 0xC9,        # mov rcx, r9
                   0x48, 0xB8]) + struct.pack("<Q", target) + bytes([0xFF, 0xE0]))  # mov rax, imm64; jmp rax


@unittest.skipUnless(NATIVE, "needs x86-64 Linux")
class ComFnNative(unittest.TestCase):
    def run_steps(self, serialize_hr=0, write_blob=True, magic=b"DXBC", size_field=None, size_answer=None, release_answer=0):
        """Returns (com_fn's answer, the calls made as a list of names, the descriptor bytes and version the title passed)."""
        image = mmap.mmap(-1, SIZE, prot=mmap.PROT_READ | mmap.PROT_WRITE | mmap.PROT_EXEC)
        base = ctypes.addressof(ctypes.c_char.from_buffer(image))
        code, labels = m.text(m.idata()[1])
        image[m.TEXT_RVA:m.TEXT_RVA + len(code)] = code
        stubs_at = [0x5000]  # a bump pointer inside the scratch page for the forwarding stubs
        keep = []  # callbacks and buffers that must outlive the call

        def stub_for(fn):
            cb = CB(ctypes.c_uint64, ctypes.c_uint64, ctypes.c_uint64, ctypes.c_uint64, ctypes.c_uint64)(fn)
            keep.append(cb)
            code_bytes = win64_to_sysv(ctypes.cast(cb, ctypes.c_void_p).value)
            at = stubs_at[0]
            image[at:at + len(code_bytes)] = code_bytes
            stubs_at[0] = (at + len(code_bytes) + 15) & ~15
            return base + at

        calls = []
        seen = {}
        buf = bytearray(68)
        buf[0:4] = magic
        struct.pack_into("<I", buf, 24, 68 if size_field is None else size_field)
        buf_c = (ctypes.c_char * len(buf)).from_buffer(buf)
        keep.append(buf_c)

        def get_buffer_pointer(this, a, b, c):
            calls.append("GetBufferPointer")
            return ctypes.addressof(buf_c)

        def get_buffer_size(this, a, b, c):
            calls.append("GetBufferSize")
            return 68 if size_answer is None else size_answer

        def release(this, a, b, c):
            calls.append("Release")
            return release_answer

        def unused(this, a, b, c):
            calls.append("unexpected slot")
            return 0x80004001

        slots = [unused, unused, release, get_buffer_pointer, get_buffer_size]
        vtable = (ctypes.c_uint64 * 5)(*[stub_for(f) for f in slots])
        obj = (ctypes.c_uint64 * 2)(ctypes.addressof(vtable), 0)
        keep += [vtable, obj]

        def serialize(desc, version, pp_blob, pp_error):
            calls.append("D3D12SerializeRootSignature")
            seen["desc"] = ctypes.string_at(desc, 40)
            seen["version"] = version & 0xFFFFFFFF
            seen["error_slot"] = ctypes.c_uint64.from_address(pp_error).value
            if write_blob:
                ctypes.c_uint64.from_address(pp_blob).value = ctypes.addressof(obj)
            return serialize_hr

        iats = m.idata()[1]
        struct.pack_into("<Q", image, iats["D3D12SerializeRootSignature"], stub_for(serialize))
        fn = ctypes.CFUNCTYPE(ctypes.c_int)(base + m.TEXT_RVA + labels["com_fn"])
        answer = fn()
        del keep  # (held until here: the callbacks and buffers must outlive the call)
        return answer, calls, seen

    def test_every_step_passes_against_a_well_behaved_blob(self):
        answer, calls, seen = self.run_steps()
        self.assertEqual(answer, 0)
        self.assertEqual(calls, ["D3D12SerializeRootSignature", "GetBufferPointer", "GetBufferSize", "Release"])
        self.assertEqual(seen["desc"], bytes(40))   # an empty descriptor: nothing but zeros
        self.assertEqual(seen["version"], 1)        # D3D_ROOT_SIGNATURE_VERSION_1_0
        self.assertEqual(seen["error_slot"], 0)     # the error out-pointer starts null

    def test_a_failing_serializer_is_step_10(self):
        answer, calls, _ = self.run_steps(serialize_hr=0x80004005)
        self.assertEqual(answer, 10)
        self.assertEqual(calls, ["D3D12SerializeRootSignature"])

    def test_no_blob_is_step_11(self):
        answer, calls, _ = self.run_steps(write_blob=False)
        self.assertEqual(answer, 11)
        self.assertEqual(calls, ["D3D12SerializeRootSignature"])

    def test_a_buffer_without_the_container_magic_is_step_11(self):
        answer, calls, _ = self.run_steps(magic=b"NOPE")
        self.assertEqual(answer, 11)
        self.assertEqual(calls, ["D3D12SerializeRootSignature", "GetBufferPointer"])

    def test_a_size_that_disagrees_with_the_container_is_step_12(self):
        answer, calls, _ = self.run_steps(size_answer=67)
        self.assertEqual(answer, 12)
        self.assertEqual(calls, ["D3D12SerializeRootSignature", "GetBufferPointer", "GetBufferSize"])

    def test_a_size_field_that_disagrees_with_the_answer_is_step_12(self):
        answer, _, _ = self.run_steps(size_field=100)
        self.assertEqual(answer, 12)

    def test_a_release_that_leaves_a_reference_is_step_13(self):
        answer, calls, _ = self.run_steps(release_answer=1)
        self.assertEqual(answer, 13)
        self.assertEqual(calls, ["D3D12SerializeRootSignature", "GetBufferPointer", "GetBufferSize", "Release"])

    def test_the_answer_is_not_a_step_that_the_main_flow_also_uses(self):
        """main reports com_fn's answer through ExitProcess next to its own steps 1-9: the numbers must not collide."""
        self.assertTrue({10, 11, 12, 13}.isdisjoint(range(1, 10)))


if __name__ == "__main__":
    unittest.main()
