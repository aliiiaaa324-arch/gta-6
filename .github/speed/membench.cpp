// What reading the title's 38 MiB of descriptors costs: the loop of 0.7.5, the one of NEON, and the digest. Cold: other memory is read in between.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../d3d12_vulkan/platform/fault_guard.h"
extern "C" {
int old_compare(const void*, const void*, std::size_t);
// what fault_guard.cpp asks of the engine
std::uint64_t gta6rt_isa_enter_host_from_signal(void) { return 0; }
void gta6rt_isa_leave_host_to_signal(std::uint64_t) {}
int gta6rt_vm_outside_overlaps(std::uint64_t, std::uint64_t) { return 0; }
void* gta6rt_vm_outside_host(const void* va, std::uint64_t*) { return const_cast<void*>(va); }
}
__asm__(R"(
    .text
    .p2align 4
    .globl _old_compare
_old_compare:
    cmp x2, #16
    b.lo 3f
1:
    ldp x3, x4, [x0]
    ldp x5, x6, [x1]
    eor x3, x3, x5
    eor x4, x4, x6
    orr x3, x3, x4
    cbnz x3, 4f
    add x0, x0, #16
    add x1, x1, #16
    sub x2, x2, #16
    cmp x2, #16
    b.hs 1b
3:
    mov w0, #0
    ret
4:
    mov w0, #1
    ret
)");
int main() {
    namespace fg = rthost::fault_guard;
    constexpr std::size_t kBytes = 38912u << 10, kChunk = 64u << 10;
    std::vector<unsigned char> a(kBytes), b(kBytes), other(64u << 20, 1);
    for (std::size_t i = 0; i < kBytes; ++i) a[i] = b[i] = (unsigned char)(i * 7 + (i >> 9));
    std::vector<fg::PageDigest> d(kBytes / 4096);
    std::vector<double> t[5];
    unsigned long sink = 0;
    const auto run = [&](std::vector<double>& out, auto fn) {
        for (std::size_t i = 0; i < other.size(); i += 64) sink += other[i]++;
        const auto s = std::chrono::steady_clock::now();
        for (std::size_t c = 0; c < kBytes; c += kChunk) sink += fn(c);
        out.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count());
    };
    for (int round = 0; round < 41; ++round) {
        run(t[0], [&](std::size_t c) { return old_compare(a.data() + c, b.data() + c, kChunk); });
        run(t[1], [&](std::size_t c) { return fg::compare(a.data() + c, b.data() + c, kChunk); });
        run(t[2], [&](std::size_t c) { return !fg::digest(a.data() + c, 16, d.data() + c / 4096); });
        run(t[3], [&](std::size_t c) { return !fg::copy(b.data() + c, a.data() + c, kChunk); });
        run(t[4], [&](std::size_t c) { std::memcpy(b.data() + c, a.data() + c, kChunk); return 0; });
    }
    const char* names[] = {"compare of 0.7.5", "compare", "digest", "guarded copy", "memcpy"};
    for (int i = 0; i < 5; ++i) {
        std::sort(t[i].begin(), t[i].end());
        std::printf("38 MiB, %s: %.3f ms (middle of 41; %.3f the best, %.3f the worst)\n", names[i], t[i][20], t[i][0], t[i][40]);
    }
    return sink == 42;
}
