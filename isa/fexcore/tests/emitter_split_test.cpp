// Tests of the split ("W^X") code memory support patched into FEXCore's emitter (third_party/fex/patches/0004-split-jit.diff):
// ARMEmitter::Buffer's write delta, the label patching of ARMEmitter::Emitter::Bind, and the helpers of FEXCore/Utils/SplitJIT.h.
//
// The emitter is header-only and architecture-independent (it writes ARM64 machine code on any host), so this runs on Linux in CI. The
// memory is the real thing: one memfd mapped twice, once read+execute (the run view: the emitter's cursor and labels are addresses of
// it) and once read+write (the write view: every byte is stored there). The program the emitter writes uses every kind of label that
// Bind patches after the fact (conditional/compare branch, unconditional branch, test-and-branch, literal load, adr, long address
// generation) plus alignment padding, data and a string, and the bytes that end up in the pages are compared with the same program
// emitted into ordinary memory. Nothing may be stored through the run view: it is mapped read-only, so a store would end the test.
//
//   clang++ -std=c++20 -O1 -Wall -Wextra -Werror -I third_party/fex/src/CodeEmitter -I third_party/fex/src/FEXCore/include \
//       -I third_party/fex/src/External/fmt/include -I third_party/fex/src isa/fexcore/tests/emitter_split_test.cpp -o emitter_split_test
#include <CodeEmitter/Emitter.h>
#include <FEXCore/Utils/SplitJIT.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <errno.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

// What FEXCore/Source/Utils/Allocator.cpp provides in the real build: the split view variable, and the aligned allocator that the
// emitter's label vectors (fextl) go through.
namespace FEXCore::Allocator {
SplitJITView SplitJIT {};
void* aligned_alloc(size_t Alignment, size_t Size) {
    return ::aligned_alloc(Alignment, (Size + Alignment - 1) / Alignment * Alignment);
}
void aligned_free(void* Ptr) {
    ::free(Ptr);
}
}  // namespace FEXCore::Allocator

namespace {

int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++g_checks;                                                                \
        if (!(cond)) {                                                             \
            ++g_failed;                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                          \
    } while (0)

constexpr size_t kSize = 1 << 16;

// A program that makes Bind patch every label type, and writes alignment, data and a string through the buffer.
void emit_program(ARMEmitter::Emitter& e) {
    using namespace ARMEmitter;
    ForwardLabel l_cbz, l_b, l_tbz, l_ldr, l_adr, l_long, l_bcond;
    BackwardLabel l_loop;

    e.nop();
    (void)e.Bind(&l_loop);
    e.movz(Size::i64Bit, Reg::r1, 1);
    (void)e.cbz(Size::i64Bit, Reg::r0, &l_cbz);
    (void)e.b(&l_b);
    e.movz(Size::i64Bit, Reg::r2, 2);
    (void)e.tbz(Reg::r3, 5, &l_tbz);
    (void)e.b(Condition::CC_NE, &l_bcond);
    e.nop();
    (void)e.Bind(&l_cbz);
    e.ldr(XReg::x4, &l_ldr);
    (void)e.adr(Reg::r5, &l_adr);
    (void)e.LongAddressGen(Reg::r6, &l_long);
    (void)e.Bind(&l_bcond);
    (void)e.cbnz(Size::i32Bit, Reg::r7, &l_loop);  // backward
    (void)e.Bind(&l_b);
    (void)e.Bind(&l_tbz);
    e.EmitString("split-jit");
    e.dc8(0);
    e.Align(16);
    (void)e.Bind(&l_adr);
    e.dc64(0x1122334455667788ull);
    (void)e.Bind(&l_ldr);
    e.dc64(0xAABBCCDD99887766ull);
    e.dc32(0xDEADBEEFu);
    e.dc16(0xCAFE);
    e.Align(16);
    (void)e.Bind(&l_long);
    e.ret();
}

struct Aliased {
    uint8_t* run = nullptr;
    uint8_t* write = nullptr;
    int fd = -1;
    bool map() {
        fd = memfd_create("emitter_split_test", 0);
        if (fd < 0 || ftruncate(fd, kSize) != 0) return false;
        void* r = mmap(nullptr, kSize, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
        void* w = mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (r == MAP_FAILED || w == MAP_FAILED) return false;
        run = static_cast<uint8_t*>(r);
        write = static_cast<uint8_t*>(w);
        return true;
    }
    ~Aliased() {
        if (run) munmap(run, kSize);
        if (write) munmap(write, kSize);
        if (fd >= 0) close(fd);
    }
};

uint32_t word(const uint8_t* p, size_t i) {
    uint32_t v;
    std::memcpy(&v, p + i * 4, 4);
    return v;
}

}  // namespace

int main() {
    // Reference: the program in ordinary memory, no delta.
    uint8_t* plain = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(plain != MAP_FAILED);
    ARMEmitter::Emitter ref(plain, kSize);
    CHECK(ref.GetWriteDelta() == 0);
    emit_program(ref);
    const size_t used = ref.GetCursorOffset();
    CHECK(used > 80 && used % 4 == 0);
    CHECK(word(plain, 0) == 0xD503201Fu);                  // nop
    CHECK(word(plain, used / 4 - 1) == 0xD65F03C0u);       // ret, after the long-address-gen target was bound

    Aliased m;
    if (!m.map()) {
        std::fprintf(stderr, "SKIP: this sandbox cannot map a memfd twice (%s)\n", std::strerror(errno));
        std::printf("emitter_split_test: skipped\n");
        return 0;
    }
    // The two views are the same pages.
    m.write[3] = 0x5A;
    CHECK(m.run[3] == 0x5A);
    m.write[3] = 0;

    // The run view really is read-only here (otherwise a passing test below would prove nothing): a store through it ends a child.
    {
        const pid_t pid = fork();
        if (pid == 0) {
            *const_cast<volatile uint8_t*>(m.run + 8) = 1;
            _exit(0);  // not reached when the store faults
        }
        int status = 0;
        CHECK(pid > 0 && waitpid(pid, &status, 0) == pid);
        CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
    }

    // The same program through the run view's addresses, stored through the write view.
    ARMEmitter::Emitter e(m.run, kSize);
    e.SetWriteDelta(static_cast<uintptr_t>(m.write - m.run));
    CHECK(e.GetWriteDelta() == static_cast<uintptr_t>(m.write - m.run));
    CHECK(e.GetBufferBase() == m.run);
    emit_program(e);
    CHECK(e.GetCursorOffset() == used);
    CHECK(e.GetCursorAddress<uint8_t*>() == m.run + used);  // the cursor stays an address of the run view
    CHECK(std::memcmp(m.write, plain, used) == 0);          // every byte, including the ones Bind patched, got there
    CHECK(std::memcmp(m.run, plain, used) == 0);            // and the run view sees them

    // WritableAddress, SetBuffer resets the delta.
    CHECK(e.WritableAddress(m.run + 40) == m.write + 40);
    uint8_t scratch[64] = {};
    e.SetBuffer(scratch, sizeof scratch);
    CHECK(e.GetWriteDelta() == 0 && e.WritableAddress(scratch) == scratch);

    // A second emission into the same pages (a rewritten block): still equal.
    ARMEmitter::Emitter e2(m.run + 4096, kSize - 4096);
    e2.SetWriteDelta(static_cast<uintptr_t>(m.write - m.run));
    emit_program(e2);
    CHECK(std::memcmp(m.write + 4096, plain, used) == 0);

    // ---- FEXCore/Utils/SplitJIT.h
    using namespace FEXCore::Allocator;
    CHECK(!IsSplitJIT());
    int local = 0;
    CHECK(WritableCodeAddress(&local) == &local);   // not split: the same address
    CHECK(CodeWriteDelta(m.run + 16) == 0);
    SplitJIT.RunBase = reinterpret_cast<uintptr_t>(m.run);
    SplitJIT.Size = kSize;
    SplitJIT.WriteDelta = static_cast<uintptr_t>(m.write - m.run);
    CHECK(IsSplitJIT());
    CHECK(WritableCodeAddress(static_cast<void*>(m.run + 24)) == m.write + 24);
    CHECK(WritableCodeAddress(m.run) == m.write);
    CHECK(WritableCodeAddress(m.run + kSize - 1) == m.write + kSize - 1);
    CHECK(WritableCodeAddress(m.run + kSize) == m.run + kSize);   // one past the end: not in the view
    CHECK(WritableCodeAddress(m.run - 1) == m.run - 1);
    CHECK(WritableCodeAddress(&local) == &local);
    CHECK(CodeWriteDelta(m.run + 100) == SplitJIT.WriteDelta);
    uint32_t* w32 = WritableCodeAddress(reinterpret_cast<uint32_t*>(m.run + 64));
    CHECK(reinterpret_cast<uint8_t*>(w32) == m.write + 64);
    *w32 = 0x12345678u;
    CHECK(word(m.run, 16) == 0x12345678u);
    SplitJIT = {};
    CHECK(!IsSplitJIT());

    std::printf("emitter_split_test: %d checks, %d failed, program of %zu bytes\n", g_checks, g_failed, used);
    return g_failed ? 1 : 0;
}
