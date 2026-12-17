// Tests of isa/fexcore/jit_arena.h: the allocator inside the split JIT arena, the arena's two views, and the order in which the arena is
// made ready. Plain C++ (no FEX, no iOS): it runs in the Linux job of CI, and on the Mac and in the iOS Simulator job too.
//
// On Linux the arena is the real thing: one memfd mapped twice, once read+write (the write view) and once read+execute (the run
// view). The test writes machine code through the first, calls it through the second, rewrites it, and calls it again, so the
// W^X split itself (not only its bookkeeping) is checked on real memory.
//
//   g++ -std=c++17 -O1 -Wall -Wextra -Werror -pthread -I isa/fexcore isa/fexcore/tests/jit_arena_test.cpp -o jit_arena_test
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "jit_arena.h"

using namespace gta6rt::fex::jit;

namespace {

int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failed;                                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                      \
        }                                                                                            \
    } while (0)

constexpr size_t P = kPage;

// ---- ExtentAllocator ---------------------------------------------------------------------------------------------------

void test_allocator_basics() {
    ExtentAllocator a(10 * P);
    CHECK(a.size() == 10 * P && a.used() == 0 && a.free_bytes() == 10 * P && a.largest_free() == 10 * P && a.consistent());
    CHECK(a.allocate(0) == ExtentAllocator::npos);
    CHECK(a.allocate(11 * P) == ExtentAllocator::npos);
    const size_t x = a.allocate(1);  // one byte takes a whole page
    CHECK(x == 0 && a.used() == P && a.live_count() == 1);
    const size_t y = a.allocate(P + 1);  // two pages
    CHECK(y == P && a.used() == 3 * P);
    CHECK(a.consistent());

    CHECK(!a.release(x, 2 * P));        // wrong size: refused
    CHECK(!a.release(x + P, P));        // not an allocation start
    CHECK(!a.release(x, 0));
    CHECK(a.used() == 3 * P && a.consistent());
    CHECK(a.release(x, 1));             // the size that was asked for rounds to the allocation
    CHECK(!a.release(x, 1));            // twice
    CHECK(a.release(y, P + 1));
    CHECK(a.used() == 0 && a.largest_free() == 10 * P && a.consistent());
    CHECK(a.peak() == 3 * P);
}

void test_allocator_coalescing_and_first_fit() {
    ExtentAllocator a(8 * P);
    size_t o[8];
    for (auto& v : o) v = a.allocate(P);
    CHECK(a.free_bytes() == 0 && a.allocate(1) == ExtentAllocator::npos);
    // Free pages 1, 3, 5: three separate holes of one page.
    CHECK(a.release(o[1], P) && a.release(o[3], P) && a.release(o[5], P));
    CHECK(a.largest_free() == P && a.consistent());
    CHECK(a.allocate(2 * P) == ExtentAllocator::npos);  // no hole of two pages yet
    // Free page 2: pages 1-3 join into one hole of three.
    CHECK(a.release(o[2], P));
    CHECK(a.largest_free() == 3 * P && a.consistent());
    // First fit: a one-page request takes the first hole (offset of page 1), not the last.
    CHECK(a.allocate(P) == o[1]);
    // Free page 4 and 0: 0 joins nothing in front, 4 joins page 3's hole and page 5's.
    CHECK(a.release(o[4], P) && a.release(o[0], P));
    CHECK(a.consistent());
    CHECK(a.allocate(4 * P) == o[2]);  // pages 2..5
    CHECK(a.consistent());
}

// Random allocate and release against a plain model of which pages are taken.
void test_allocator_random() {
    constexpr size_t kPages = 64;
    ExtentAllocator a(kPages * P);
    std::mt19937 rng(12345);
    struct Live {
        size_t off, bytes;
    };
    std::vector<Live> live;
    std::vector<bool> taken(kPages, false);
    for (int step = 0; step < 20000; ++step) {
        if (live.empty() || (rng() % 100) < 55) {
            const size_t bytes = 1 + rng() % (6 * P);
            const size_t off = a.allocate(bytes);
            if (off != ExtentAllocator::npos) {
                const size_t first = off / P, n = round_up(bytes, P) / P;
                CHECK(off % P == 0 && first + n <= kPages);
                for (size_t i = first; i < first + n; ++i) {
                    CHECK(!taken[i]);  // never hands out a page twice
                    taken[i] = true;
                }
                live.push_back({off, bytes});
            } else {
                // Refused: there must really be no hole that large.
                const size_t n = round_up(bytes, P) / P;
                size_t run = 0, best = 0;
                for (size_t i = 0; i < kPages; ++i) {
                    run = taken[i] ? 0 : run + 1;
                    best = run > best ? run : best;
                }
                CHECK(best < n);
            }
        } else {
            const size_t k = rng() % live.size();
            const Live l = live[k];
            live[k] = live.back();
            live.pop_back();
            CHECK(a.release(l.off, l.bytes));
            const size_t first = l.off / P, n = round_up(l.bytes, P) / P;
            for (size_t i = first; i < first + n; ++i) taken[i] = false;
        }
        if (step % 500 == 0) CHECK(a.consistent());
    }
    for (const auto& l : live) CHECK(a.release(l.off, l.bytes));
    CHECK(a.used() == 0 && a.largest_free() == kPages * P && a.consistent());
}

// ---- Arena on ordinary memory ------------------------------------------------------------------------------------------

void test_arena_plain_memory() {
    std::vector<uint8_t> raw(2 * 8 * P + P);
    uint8_t* base = reinterpret_cast<uint8_t*>(round_up(reinterpret_cast<uintptr_t>(raw.data()), P));
    uint8_t* run = base;
    uint8_t* write = base + 8 * P;
    Arena arena(run, write, 8 * P);
    CHECK(arena.size() == 8 * P);
    CHECK(arena.write_delta() == static_cast<uintptr_t>(8 * P));
    CHECK(arena.contains(run) && arena.contains(run + 8 * P - 1) && !arena.contains(run + 8 * P) && !arena.contains(run - 1));
    CHECK(arena.contains(run, 8 * P) && !arena.contains(run, 8 * P + 1) && !arena.contains(run + P, 8 * P));
    CHECK(!arena.contains(nullptr));

    // Dirty the write view, then allocate: the range comes back zeroed, through the write view.
    std::memset(write, 0xEE, 8 * P);
    void* a = arena.allocate(3 * P - 5);
    CHECK(a == run);
    for (size_t i = 0; i < 3 * P; ++i)
        if (write[i] != 0) {
            CHECK(false);
            break;
        }
    CHECK(write[3 * P] == 0xEE);  // only the allocation is cleared
    CHECK(arena.writable(a) == write);
    CHECK(arena.writable(static_cast<uint8_t*>(a) + 123) == write + 123);
    int outside = 0;
    CHECK(arena.writable(&outside) == &outside);  // not in the arena: the same address

    void* b = arena.allocate(5 * P);
    CHECK(b == run + 3 * P);
    CHECK(arena.allocate(1) == nullptr);  // full
    auto st = arena.stats();
    CHECK(st.used == 8 * P && st.live == 2 && st.refused == 1 && st.largest_free == 0);
    CHECK(!arena.release(run + P, 3 * P - 5));  // not a start
    CHECK(!arena.release(&outside, 1));
    CHECK(arena.release(a, 3 * P - 5));
    CHECK(arena.release(b, 5 * P));
    st = arena.stats();
    CHECK(st.used == 0 && st.peak == 8 * P && st.largest_free == 8 * P);
}

void test_arena_threads() {
    std::vector<uint8_t> raw(2 * 64 * P + P);
    uint8_t* base = reinterpret_cast<uint8_t*>(round_up(reinterpret_cast<uintptr_t>(raw.data()), P));
    Arena arena(base, base + 64 * P, 64 * P);
    std::vector<std::thread> ts;
    std::vector<int> bad(8, 0);
    for (int t = 0; t < 8; ++t)
        ts.emplace_back([&, t] {
            std::mt19937 rng(100 + t);
            for (int i = 0; i < 4000; ++i) {
                const size_t bytes = 1 + rng() % (3 * P);
                void* p = arena.allocate(bytes);
                if (!p) continue;
                // Each thread stamps its own range; if two threads were ever given the same page the stamp would change.
                uint8_t* w = static_cast<uint8_t*>(arena.writable(p));
                std::memset(w, 0x40 + t, round_up(bytes, P));
                for (size_t k = 0; k < round_up(bytes, P); k += P)
                    if (w[k] != 0x40 + t) bad[t]++;
                if (!arena.release(p, bytes)) bad[t]++;
            }
        });
    for (auto& th : ts) th.join();
    int total = 0;
    for (int v : bad) total += v;
    CHECK(total == 0);
    CHECK(arena.stats().used == 0);
}

// ---- real aliasing (Linux) ---------------------------------------------------------------------------------------------

#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))

#if defined(__x86_64__)
// mov eax, imm32 ; ret
void emit_return(uint8_t* w, uint32_t v) {
    w[0] = 0xB8;
    std::memcpy(w + 1, &v, 4);
    w[5] = 0xC3;
}
#else
// movz w0, #imm16 ; ret
void emit_return(uint8_t* w, uint32_t v) {
    const uint32_t movz = 0x52800000u | ((v & 0xFFFFu) << 5);
    const uint32_t ret = 0xD65F03C0u;
    std::memcpy(w, &movz, 4);
    std::memcpy(w + 4, &ret, 4);
}
#endif

struct Aliased {
    uint8_t* run = nullptr;
    uint8_t* write = nullptr;
    size_t size = 0;
    int fd = -1;
    bool map(size_t bytes) {
        size = bytes;
        fd = memfd_create("jit_arena_test", 0);
        if (fd < 0 || ftruncate(fd, static_cast<off_t>(bytes)) != 0) return false;
        void* r = mmap(nullptr, bytes, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
        void* w = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (r == MAP_FAILED || w == MAP_FAILED) return false;
        run = static_cast<uint8_t*>(r);
        write = static_cast<uint8_t*>(w);
        return true;
    }
    ~Aliased() {
        if (run) munmap(run, size);
        if (write) munmap(write, size);
        if (fd >= 0) close(fd);
    }
};

void flush(void* p, size_t n) {
    __builtin___clear_cache(static_cast<char*>(p), static_cast<char*>(p) + n);
}

void test_arena_real_aliasing() {
    Aliased m;
    if (!m.map(16 * P)) {
        std::fprintf(stderr, "SKIP real aliasing: this sandbox cannot map a memfd twice (%s)\n", std::strerror(errno));
        return;
    }
    Arena arena(m.run, m.write, m.size);
    // The two views really are the same pages.
    m.write[5] = 0x7B;
    CHECK(m.run[5] == 0x7B);

    void* f = arena.allocate(P);
    CHECK(f != nullptr && arena.contains(f));
    uint8_t* w = static_cast<uint8_t*>(arena.writable(f));
    CHECK(w == m.write + (static_cast<uint8_t*>(f) - m.run));
    emit_return(w, 42);
    flush(f, 16);
    using Fn = int (*)();
    CHECK(reinterpret_cast<Fn>(f)() == 42);
    emit_return(w, 99);  // rewritten through the write view, run through the run view
    flush(f, 16);
    CHECK(reinterpret_cast<Fn>(f)() == 99);

    // A second range, released and reused: it is zeroed again, and a function written there runs.
    void* g = arena.allocate(2 * P);
    CHECK(g == static_cast<uint8_t*>(f) + P);
    emit_return(static_cast<uint8_t*>(arena.writable(g)), 7);
    flush(g, 16);
    CHECK(reinterpret_cast<Fn>(g)() == 7);
    CHECK(arena.release(g, 2 * P));
    void* h = arena.allocate(P);
    CHECK(h == g);
    CHECK(static_cast<uint8_t*>(arena.writable(h))[0] == 0);
    CHECK(arena.release(h, P) && arena.release(f, P));
}
#else
void test_arena_real_aliasing() {
    std::fprintf(stderr, "SKIP real aliasing: only built for Linux on x86-64 or arm64\n");
}
#endif

// ---- the order of the stages -------------------------------------------------------------------------------------------

class Fake : public Platform {
public:
    std::vector<std::string> calls;
    std::vector<std::string> notes;
    bool debugged = true;
    int debugged_after = 0;  // become attached after this many polls
    int polls = 0;
    std::string fail_at;     // the call that fails ("map", "prepare", ...)
    bool mapped = false, prepared = false, writable = false, detached = false;
    bool order_ok = true;

    bool fail(const char* what, std::string& e) {
        calls.push_back(what);
        if (fail_at == what) {
            e = std::string("the ") + what + " step failed";
            return true;
        }
        return false;
    }
    bool debugger_attached() override {
        calls.push_back("debugger_attached");
        return polls++ >= debugged_after && debugged;
    }
    void pause_ms(unsigned) override { calls.push_back("pause"); }
    bool map(size_t, std::string& e) override {
        if (fail("map", e)) return false;
        mapped = true;
        return true;
    }
    bool prepare(size_t, std::string& e) override {
        if (!mapped) order_ok = false;
        if (fail("prepare", e)) return false;
        prepared = true;
        return true;
    }
    bool make_writable(std::string& e) override {
        if (!prepared) order_ok = false;  // the debugger must have prepared the pages before the second view is made writable
        if (fail("make_writable", e)) return false;
        writable = true;
        return true;
    }
    bool detach(std::string& e) override {
        if (!prepared || !writable) order_ok = false;  // all pages prepared before the debugger is told it may go
        if (fail("detach", e)) return false;
        detached = true;
        return true;
    }
    bool probe(std::string& e) override {
        if (!detached) order_ok = false;
        if (fail("probe", e)) return false;
        return true;
    }
    bool install(std::string& e) override {
        if (!detached) order_ok = false;
        if (fail("install", e)) return false;
        return true;
    }
    void unmap() override {
        calls.push_back("unmap");
        mapped = prepared = writable = detached = false;
    }
    void note(const std::string& l) override { notes.push_back(l); }

    int count(const std::string& c) const {
        int n = 0;
        for (const auto& x : calls) n += x == c;
        return n;
    }
    size_t index(const std::string& c) const {
        for (size_t i = 0; i < calls.size(); ++i)
            if (calls[i] == c) return i;
        return calls.size();
    }
};

void test_acquire_happy_path() {
    Fake f;
    Options o;
    o.arena_bytes = 64 * P;
    const Report r = acquire(f, o);
    CHECK(r.ok && r.failed_at == Stage::Ready);
    CHECK(f.order_ok);
    CHECK(f.count("prepare") == 1);  // one region, the whole arena, once
    CHECK(f.count("unmap") == 0);
    const char* order[] = {"debugger_attached", "map", "prepare", "make_writable", "detach", "probe", "install"};
    size_t last = 0;
    for (const char* c : order) {
        CHECK(f.index(c) < f.calls.size());
        CHECK(f.index(c) >= last);
        last = f.index(c);
    }
    CHECK(!f.notes.empty() && f.notes.back() == "jit: ready");
}

void test_acquire_without_debugger() {
    Fake f;
    f.debugged = false;
    Options o;
    o.arena_bytes = 4 * P;
    const Report r = acquire(f, o);
    CHECK(!r.ok && r.failed_at == Stage::Debugger);
    CHECK(r.error.find("debugger") != std::string::npos);
    // Nothing was mapped, prepared or detached: preparing is a break instruction, and without a debugger it ends the process.
    CHECK(f.count("map") == 0 && f.count("prepare") == 0 && f.count("detach") == 0 && f.count("install") == 0);
    CHECK(f.count("pause") == 0);  // wait_for_debugger_ms is 0: no waiting
}

void test_acquire_waits_for_debugger() {
    Fake f;
    f.debugged_after = 3;
    Options o;
    o.arena_bytes = 4 * P;
    o.wait_for_debugger_ms = 1000;
    o.poll_ms = 100;
    CHECK(acquire(f, o).ok);
    CHECK(f.count("pause") == 3);
    CHECK(f.order_ok);

    Fake g;
    g.debugged = false;
    o.wait_for_debugger_ms = 450;
    const Report r = acquire(g, o);
    CHECK(!r.ok && r.failed_at == Stage::Debugger);
    CHECK(g.count("pause") == 5);  // 0,100,...,400 waited, the next check would exceed 450
    CHECK(g.count("map") == 0);
}

void test_acquire_simulator_needs_no_debugger() {
    Fake f;
    f.debugged = false;  // would fail if asked
    Options o;
    o.arena_bytes = 4 * P;
    o.need_debugger = false;
    CHECK(acquire(f, o).ok);
    CHECK(f.count("debugger_attached") == 0);
}

void test_acquire_failures() {
    const struct {
        const char* at;
        Stage stage;
        bool unmapped;
    } cases[] = {
        {"map", Stage::Map, false},
        {"prepare", Stage::Prepare, true},
        {"make_writable", Stage::MakeWritable, true},
        {"detach", Stage::Detach, true},
        {"probe", Stage::Probe, true},
        {"install", Stage::Install, true},
    };
    for (const auto& c : cases) {
        Fake f;
        f.fail_at = c.at;
        Options o;
        o.arena_bytes = 4 * P;
        const Report r = acquire(f, o);
        CHECK(!r.ok);
        CHECK(r.failed_at == c.stage);
        CHECK(r.error == std::string("the ") + c.at + " step failed");
        CHECK(f.count("unmap") == (c.unmapped ? 1 : 0));
        // Nothing after the failed stage ran.
        bool seen = false;
        for (const auto& call : f.calls) {
            if (seen && call != "unmap") CHECK(false);
            if (call == c.at) seen = true;
        }
        CHECK(!f.notes.empty() && f.notes.back().find(r.error) != std::string::npos);
        CHECK(f.order_ok);
    }
}

void test_acquire_bad_size() {
    Fake f;
    Options o;
    o.arena_bytes = 0;
    CHECK(!acquire(f, o).ok && f.calls.empty());
    o.arena_bytes = P + 1;
    CHECK(!acquire(f, o).ok && f.calls.empty());
}

void test_sizes() {
    CHECK(arena_bytes_for(64u << 20, 3) % kPage == 0);
    CHECK(arena_bytes_for(64u << 20, 3) >= (192u << 20) + kDispatcherBytes);
    CHECK(arena_bytes_for(16384, 1) == round_up(16384 + 2 * kDispatcherBytes, kPage));
    // The two helpers are inverses of each other, and the buffers always fit.
    for (size_t mib : {64u, 96u, 128u, 192u, 256u, 384u, 512u, 1000u}) {
        const size_t arena = mib << 20;
        for (unsigned n : {1u, 2u, 3u, 4u}) {
            const size_t each = code_buffer_bytes_for(arena, n);
            if (!each) continue;
            CHECK(each % kPage == 0 && each >= (16u << 20));
            CHECK(arena_bytes_for(each, n) <= arena);          // n buffers and the dispatcher fit
            CHECK(arena_bytes_for(each + kPage, n) > arena);   // and one page more per buffer would not
        }
    }
    CHECK(code_buffer_bytes_for(32u << 20, 4) == 0);   // 8 MiB each: below FEXCore's smallest buffer
    CHECK(code_buffer_bytes_for(256u << 20, 0) == 0);
    CHECK(code_buffer_bytes_for(2 * kDispatcherBytes, 1) == 0);
    CHECK(code_buffer_bytes_for(256u << 20, 4) > (63u << 20) && code_buffer_bytes_for(256u << 20, 4) < (64u << 20));
    static_assert(kPage == 16384, "arm64 Apple page");
    static_assert(round_up(1, 16384) == 16384 && round_up(16384, 16384) == 16384 && round_up(16385, 16384) == 32768, "round_up");
}

}  // namespace

int main() {
    test_allocator_basics();
    test_allocator_coalescing_and_first_fit();
    test_allocator_random();
    test_arena_plain_memory();
    test_arena_threads();
    test_arena_real_aliasing();
    test_acquire_happy_path();
    test_acquire_without_debugger();
    test_acquire_waits_for_debugger();
    test_acquire_simulator_needs_no_debugger();
    test_acquire_failures();
    test_acquire_bad_size();
    test_sizes();
    std::printf("jit_arena_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
