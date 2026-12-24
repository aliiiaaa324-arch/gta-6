// Host test of MemoryProbe.cpp. It checks the probe's logic against what the same system calls do when called directly here,
// and prints the real answers of the machine it runs on (CI logs show what a macOS arm64 runner and a Linux box allow).
//
// Generated code is run only where that is known to be safe (Linux), or when PORTBETA_PROBE_EXECUTE=1 is set: on macOS the
// system may end the process when a way is refused late (that is what the marker file is for; see the test at the end).
#include "../MemoryProbe.h"

#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;
using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static const ProbeRow* find_row(const std::vector<ProbeRow>& rows, const char* key) {
    for (const auto& r : rows)
        if (r.key == key) return &r;
    return nullptr;
}
static const ExecuteAttempt* find_attempt(const std::vector<ExecuteAttempt>& v, const char* scheme) {
    for (const auto& a : v)
        if (a.scheme == scheme) return &a;
    return nullptr;
}
static int seven() { return 7; }
static bool can_map(int prot, int extra) {
    const size_t ps = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    void* p = mmap(nullptr, ps, prot, MAP_PRIVATE | MAP_ANON | extra, -1, 0);
    if (p == MAP_FAILED) return false;
    munmap(p, ps);
    return true;
}

static bool execution_is_safe_here() {
#if defined(__linux__)
    return true;
#else
    const char* e = std::getenv("PORTBETA_PROBE_EXECUTE");
    return e && *e == '1';
#endif
}

int main() {
    // ---- the safe probe
    const std::vector<ProbeRow> rows = run_memory_probe();
    static const char* const kKeys[] = {"page_size", "code_signing", "mmap_rw", "mmap_rwx", "mmap_jit", "mprotect_rx",
                                        "reserve_max", "hint_5g", "hint_below_4g"};
    CHECK(rows.size() == sizeof kKeys / sizeof kKeys[0]);
    for (size_t i = 0; i < rows.size() && i < sizeof kKeys / sizeof kKeys[0]; ++i) CHECK(rows[i].key == kKeys[i]);
    for (const auto& r : rows) {
        CHECK(!r.title.empty());
        CHECK(!r.detail.empty());
    }

    const ProbeRow* ps = find_row(rows, "page_size");
    CHECK(ps && ps->status == ProbeStatus::Info);
    CHECK(ps && ps->detail == std::to_string(sysconf(_SC_PAGESIZE) / 1024) + " KiB");

    // the answers must agree with the system calls made directly
    const ProbeRow* rw = find_row(rows, "mmap_rw");
    CHECK(rw && rw->status == ProbeStatus::Ok);
    CHECK(can_map(PROT_READ | PROT_WRITE, 0));
    const ProbeRow* rwx = find_row(rows, "mmap_rwx");
    CHECK(rwx && (rwx->status == ProbeStatus::Ok) == can_map(PROT_READ | PROT_WRITE | PROT_EXEC, 0));
    if (rwx && rwx->status == ProbeStatus::Refused) CHECK(rwx->detail.find("(") != std::string::npos);  // carries the errno
#ifdef MAP_JIT
    const ProbeRow* jit = find_row(rows, "mmap_jit");
    CHECK(jit && (jit->status == ProbeStatus::Ok) == can_map(PROT_READ | PROT_WRITE | PROT_EXEC, MAP_JIT));
#else
    const ProbeRow* jit = find_row(rows, "mmap_jit");
    CHECK(jit && jit->status == ProbeStatus::Info);
#endif
    const ProbeRow* big = find_row(rows, "reserve_max");
    CHECK(big && big->status == ProbeStatus::Info);  // every 64-bit system reserves 1 GiB of PROT_NONE
    CHECK(big && big->detail.find("GiB") != std::string::npos);
    const ProbeRow* h5 = find_row(rows, "hint_5g");
    const ProbeRow* h4 = find_row(rows, "hint_below_4g");
    CHECK(h5 && (h5->status == ProbeStatus::Ok || h5->status == ProbeStatus::Refused));
    CHECK(h4 && (h4->status == ProbeStatus::Ok || h4->status == ProbeStatus::Refused));

    // ---- the guarded call: a fault is caught, a normal call returns its value, and the process keeps going
    {
        const size_t pg = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        void* none = mmap(nullptr, pg, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
        CHECK(none != MAP_FAILED);
        const GuardedCall g = call_guarded(none);  // jumping into a PROT_NONE page
        CHECK(g.faulted);
        CHECK(g.signal == SIGSEGV || g.signal == SIGBUS);
        const GuardedCall g2 = call_guarded(none);  // and again: the handler was restored and re-installed cleanly
        CHECK(g2.faulted);
        munmap(none, pg);
        const GuardedCall g3 = call_guarded(reinterpret_cast<const void*>(&seven));
        CHECK(!g3.faulted && g3.value == 7);  // code in the program's own text runs fine
    }

    // ---- the execute probe and its marker file
    const fs::path dir = fs::temp_directory_path() / ("via_memory_probe_test_" + std::to_string(getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    CHECK(load_execute_results(dir.string()).empty());  // never run: nothing, and nothing created
    CHECK(fs::is_empty(dir));

    std::vector<ExecuteAttempt> results;
    if (execution_is_safe_here()) {
        results = run_execute_probe(dir.string());
        CHECK(results.size() == 4);
        const char* const kOrder[] = {"rwx_plain", "rw_then_rx", "map_jit", "map_jit_toggle"};
        for (const char* s : kOrder) CHECK(find_attempt(results, s) != nullptr);
        for (const auto& a : results) {
            CHECK(!a.detail.empty());
            // a refused or skipped way never claims to have run
            if (a.outcome == ExecuteAttempt::Outcome::Ran) CHECK(a.detail.find("ran") != std::string::npos);
        }
        // the plain mmap answer of the safe probe and of the execute probe agree
        const ExecuteAttempt* plain = find_attempt(results, "rwx_plain");
        if (rwx && plain && rwx->status == ProbeStatus::Refused) CHECK(plain->outcome == ExecuteAttempt::Outcome::Refused);
#if defined(__linux__)
        CHECK(plain && plain->outcome == ExecuteAttempt::Outcome::Ran);
        const ExecuteAttempt* rx = find_attempt(results, "rw_then_rx");
        CHECK(rx && rx->outcome == ExecuteAttempt::Outcome::Ran);
        const ExecuteAttempt* mj = find_attempt(results, "map_jit");
        CHECK(mj && mj->outcome == ExecuteAttempt::Outcome::Skipped);  // no MAP_JIT on Linux
#endif
        // stored: a later launch reads the same list without running anything
        const auto again = load_execute_results(dir.string());
        CHECK(again.size() == results.size());
        for (size_t i = 0; i < again.size() && i < results.size(); ++i) {
            CHECK(again[i].scheme == results[i].scheme);
            CHECK(again[i].outcome == results[i].outcome);
        }
        CHECK(!fs::exists(dir / "jit_probe_trying.txt"));  // a finished run leaves no marker
    } else {
        std::printf("note: generated code is not run on this system (set PORTBETA_PROBE_EXECUTE=1 to run it)\n");
    }

    // ---- a marker left behind by a run that ended the app: reported once, remembered, and that way is not tried again
    reset_execute_results(dir.string());
    CHECK(load_execute_results(dir.string()).empty());
    {
        std::ofstream m(dir / "jit_probe_trying.txt");
        m << "rw_then_rx\n";
    }
    const auto after_kill = load_execute_results(dir.string());
    CHECK(after_kill.size() == 1);
    CHECK(after_kill.size() == 1 && after_kill[0].scheme == "rw_then_rx" &&
          after_kill[0].outcome == ExecuteAttempt::Outcome::KilledEarlier);
    CHECK(!fs::exists(dir / "jit_probe_trying.txt"));  // converted, so it is reported once and stays stored
    const auto stored = load_execute_results(dir.string());
    CHECK(stored.size() == 1 && stored[0].outcome == ExecuteAttempt::Outcome::KilledEarlier);
    if (execution_is_safe_here()) {
        const auto rerun = run_execute_probe(dir.string());
        const ExecuteAttempt* k = find_attempt(rerun, "rw_then_rx");
        CHECK(k && k->outcome == ExecuteAttempt::Outcome::KilledEarlier);  // skipped, not run again
        CHECK(rerun.size() == 4);
    }
    reset_execute_results(dir.string());  // a reset makes every way available again
    CHECK(load_execute_results(dir.string()).empty());
    CHECK(fs::is_empty(dir));

    // ---- memory in a file: not in the footprint, on Apple's kernel as on Linux's, and gone with its room when the measuring is over
    {
        constexpr std::uint64_t kBytes = 128ull << 20;
        bool right = false;
        const FileMemoryCost cost = measure_file_memory(dir.string(), kBytes, [&](void* memory) {
            const auto* b = static_cast<const unsigned char*>(memory);
            right = b[0] == 1 && b[kBytes - 1] == 1;
        });
        const auto mib = [](std::int64_t bytes) { return static_cast<double>(bytes) / (1 << 20); };
        std::printf("128 MiB written: the footprint grew by %.1f MiB as ordinary memory, by %.1f MiB as a file\n", mib(cost.ordinary), mib(cost.file));
        CHECK(cost.error.empty() && right);
        CHECK(cost.ordinary > static_cast<std::int64_t>(kBytes / 2));
        CHECK(cost.file < static_cast<std::int64_t>(kBytes / 8) && cost.file_in_use < static_cast<std::int64_t>(kBytes / 8));
        CHECK(fs::is_empty(dir));
        const FileMemoryCost none = measure_file_memory((dir / "missing").string(), kBytes);
        CHECK(!none.error.empty() && none.ordinary == 0);
        const FileMemoryCost no_room = measure_file_memory(dir.string(), 1ull << 60);  // refused before anything is made
        CHECK(no_room.error.find("ENOSPC") != std::string::npos && fs::is_empty(dir));
    }

    // ---- the report names every row and every attempt
    {
        const std::string text = format_report("GTA VI Port test", rows, results);
        CHECK(text.find("GTA VI Port test") == 0);
        for (const auto& r : rows) CHECK(text.find(r.title) != std::string::npos);
        for (const auto& a : results) CHECK(text.find(a.scheme) != std::string::npos);
        if (results.empty()) CHECK(text.find("not run") != std::string::npos);
        std::printf("\n%s\n", text.c_str());
    }

    fs::remove_all(dir);
    std::printf("memory_probe_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
