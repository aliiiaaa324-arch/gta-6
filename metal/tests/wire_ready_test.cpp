// Host test of src/wire_ready.h, with a made-up system and, where there is one, with the pages of a real file.
#include "../src/wire_ready.h"

#include <cstdio>
#include <set>

#ifdef __linux__
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace gta6rt::metal;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Made : Pages {
    std::uint64_t time = 5'000'000'000, slow = 0;
    std::set<std::uintptr_t> in;
    int reads = 0;
    bool tells = true;
    std::uint64_t now_ns() override { return time; }
    std::size_t page_size() override { return 16384; }
    bool file_backed(std::uintptr_t at) override { return at < 0x4000'0000; }
    bool in_memory(std::uintptr_t at, std::size_t n, unsigned char* out) override {
        for (std::size_t i = 0; i < n; ++i) out[i] = in.count(at + i * 16384);
        return tells;
    }
    void read(std::uintptr_t at) override { in.insert(at), ++reads, time += slow; }
};

int main() {
    const auto* pool = reinterpret_cast<const void*>(0x1000'0000);
    constexpr std::uint64_t kPages = 1300;  // more than two calls' worth
    {
        Made m;
        WireReady w(m);
        w.before_set(), w.before_commands();
        CHECK(w.looks() == 0);  // nothing of a file: no work at all
        w.add(reinterpret_cast<const void*>(0x5000'0000), 1 << 20);
        w.before_set();
        CHECK(w.looks() == 0 && m.reads == 0);

        w.add(pool, kPages * 16384);
        w.before_set();
        CHECK(m.reads == int(kPages) && m.in.size() == kPages && *m.in.rbegin() == 0x1000'0000 + (kPages - 1) * 16384);
        for (int i = 0; i < 100; ++i) m.time += 300'000'000, w.before_commands();  // three frames a second are no pause
        CHECK(w.looks() == 1);

        m.in.erase(0x1000'0000 + 700 * 16384), m.in.erase(0x1000'0000 + 1299 * 16384);
        w.before_commands();
        CHECK(m.reads == int(kPages));
        m.time += 1'000'000'000;
        w.before_commands();
        CHECK(m.reads == int(kPages) + 2 && w.brought_in() == kPages + 2 && w.looks() == 2);

        w.remove(pool);
        m.in.clear(), m.time += 5'000'000'000;
        w.before_commands(), w.before_set();
        CHECK(m.reads == int(kPages) + 2);
    }
    {
        Made m;  // a system that does not say what is in memory: everything is read, once
        m.tells = false;
        WireReady w(m);
        w.add(pool, 10 * 16384 + 1);
        w.before_set();
        CHECK(m.reads == 11);
    }
    {
        Made m;  // so slow that the first pages may be gone at the end: looked at again
        m.slow = 100'000'000;
        WireReady w(m);
        w.add(pool, 10 * 16384);
        w.before_set();
        CHECK(m.reads == 10 && m.in.size() == 10 && w.looks() == 1);
    }
#ifdef __linux__
    {
        struct Real : Made {
            std::size_t page_size() override { return static_cast<std::size_t>(getpagesize()); }
            bool file_backed(std::uintptr_t) override { return true; }
            bool in_memory(std::uintptr_t at, std::size_t n, unsigned char* out) override { return mincore(reinterpret_cast<void*>(at), n * page_size(), out) == 0; }
            void read(std::uintptr_t at) override { ++reads, (void)*reinterpret_cast<volatile const char*>(at); }
        } m;
        const std::size_t page = m.page_size(), bytes = 1030 * page;
        char name[] = "/tmp/wire-ready.XXXXXX";
        const int fd = mkstemp(name);
        unlink(name);
        CHECK(ftruncate(fd, static_cast<off_t>(bytes)) == 0);
        void* at = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        CHECK(at != MAP_FAILED);
        madvise(at, bytes, MADV_RANDOM);
        WireReady w(m);
        w.add(at, bytes);
        w.before_set();
        std::vector<unsigned char> in(1030);
        CHECK(m.in_memory(reinterpret_cast<std::uintptr_t>(at), 1030, in.data()));
        CHECK(std::count_if(in.begin(), in.end(), [](unsigned char c) { return c & 1; }) == 1030 && m.reads > 0);
        munmap(at, bytes);
        close(fd);
    }
#endif
    std::printf("wire_ready_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
