#include "MemoryProbe.h"

#include <dlfcn.h>
#include <errno.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

#include <gta6rt/file_memory.hpp>

#if defined(__APPLE__)
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
// Not in the public SDK headers; the call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);
#endif

#ifndef MAP_ANON
#define MAP_ANON MAP_ANONYMOUS
#endif

namespace via::app {

namespace {

using Outcome = ExecuteAttempt::Outcome;

std::string errno_text(int e) {
    const char* name = "";
    switch (e) {
        case EPERM: name = "EPERM"; break;
        case EACCES: name = "EACCES"; break;
        case ENOMEM: name = "ENOMEM"; break;
        case EINVAL: name = "EINVAL"; break;
        case EAGAIN: name = "EAGAIN"; break;
        case EFAULT: name = "EFAULT"; break;
        case ENOSPC: name = "ENOSPC"; break;
        default: break;
    }
    return std::string(std::strerror(e)) + " (" + name + (*name ? ", " : "") + std::to_string(e) + ")";
}

std::string fmt_bytes(std::uint64_t b) {
    static const char* const unit[] = {"bytes", "KiB", "MiB", "GiB", "TiB"};
    int u = 0;
    while (b >= 1024 && b % 1024 == 0 && u < 4) {
        b /= 1024;
        ++u;
    }
    return std::to_string(b) + " " + unit[u];
}

std::string hex(std::uint64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(v));
    return buf;
}

std::size_t page_size() {
    const long ps = ::sysconf(_SC_PAGESIZE);
    return ps > 0 ? static_cast<std::size_t>(ps) : 4096;
}

int map_flags(int extra) { return MAP_PRIVATE | MAP_ANON | extra; }

int no_reserve() {
#ifdef MAP_NORESERVE
    return MAP_NORESERVE;
#else
    return 0;
#endif
}

std::int64_t footprint() {
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return static_cast<std::int64_t>(info.phys_footprint);
#else  // Linux keeps the same two apart: anonymous pages, and those of files
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);)
        if (line.compare(0, 8, "RssAnon:") == 0) return std::strtoll(line.c_str() + 8, nullptr, 10) * 1024;
    return 0;
#endif
}

// ---- the generated code: int f() { return 42; }
#if defined(__aarch64__)
const std::uint32_t kStub[] = {0x52800540u /* mov w0, #42 */, 0xD65F03C0u /* ret */};
#elif defined(__x86_64__)
const unsigned char kStub[] = {0xB8, 0x2A, 0x00, 0x00, 0x00, 0xC3};  // mov eax, 42 ; ret
#else
#define VIA_NO_STUB 1
#endif
constexpr int kStubResult = 42;

void flush_icache(void* p, std::size_t n) {
#if defined(__APPLE__)
    sys_icache_invalidate(p, n);
#else
    __builtin___clear_cache(static_cast<char*>(p), static_cast<char*>(p) + n);
#endif
}

// ---- running something with the fault signals caught
thread_local sigjmp_buf* t_jump = nullptr;

void on_fault(int sig) {
    if (t_jump) siglongjmp(*t_jump, sig);
    ::signal(sig, SIG_DFL);  // not ours: let the system handle it
    ::raise(sig);
}

// Runs f(arg). Returns 0, or the signal that interrupted it.
int run_caught(void (*f)(void*), void* arg) {
    static const int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGTRAP};
    struct sigaction sa;
    std::memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_fault;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_NODEFER;
    struct sigaction old[4];
    for (int i = 0; i < 4; ++i) ::sigaction(kSignals[i], &sa, &old[i]);
    sigjmp_buf jump;
    sigjmp_buf* const previous = t_jump;
    t_jump = &jump;
    int sig = sigsetjmp(jump, 1);
    if (sig == 0) f(arg);
    t_jump = previous;
    for (int i = 0; i < 4; ++i) ::sigaction(kSignals[i], &old[i], nullptr);
    return sig;
}

// ---- storage of the execute results
const char* const kTryingFile = "jit_probe_trying.txt";
const char* const kResultsFile = "jit_probe_results.txt";
const char* const kSchemes[] = {"rwx_plain", "rw_then_rx", "map_jit", "map_jit_toggle"};

std::string join(const std::string& dir, const char* name) { return dir + "/" + name; }

const char* const kOutcomeNames[] = {"ran", "refused", "faulted", "wrong_result", "ended_the_app", "skipped"};

bool outcome_from_name(const std::string& s, Outcome* o) {
    for (int i = 0; i < 6; ++i)
        if (s == kOutcomeNames[i]) {
            *o = static_cast<Outcome>(i);
            return true;
        }
    return false;
}

std::vector<ExecuteAttempt> read_results(const std::string& dir) {
    std::vector<ExecuteAttempt> out;
    std::ifstream in(join(dir, kResultsFile));
    std::string line;
    while (std::getline(in, line)) {
        const auto a = line.find('\t');
        const auto b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        ExecuteAttempt at;
        at.scheme = line.substr(0, a);
        if (!outcome_from_name(line.substr(a + 1, b - a - 1), &at.outcome)) continue;
        at.detail = line.substr(b + 1);
        out.push_back(std::move(at));
    }
    return out;
}

void write_results(const std::string& dir, const std::vector<ExecuteAttempt>& v) {
    std::ofstream out(join(dir, kResultsFile), std::ios::trunc);
    for (const auto& a : v) out << a.scheme << '\t' << kOutcomeNames[static_cast<int>(a.outcome)] << '\t' << a.detail << '\n';
}

void upsert(std::vector<ExecuteAttempt>& v, ExecuteAttempt a) {
    for (auto& e : v)
        if (e.scheme == a.scheme) {
            e = std::move(a);
            return;
        }
    v.push_back(std::move(a));
}

// ---- one way of getting executable memory, tried once
struct WriteCtx {
    void* dst;
};
void write_stub(void* c) {
#ifndef VIA_NO_STUB
    std::memcpy(static_cast<WriteCtx*>(c)->dst, kStub, sizeof kStub);
#else
    (void)c;
#endif
}

ExecuteAttempt attempt(const std::string& scheme) {
    auto done = [&](Outcome o, std::string d) { return ExecuteAttempt{scheme, o, std::move(d)}; };
#ifdef VIA_NO_STUB
    return done(Outcome::Skipped, "no code stub for this CPU");
#else
    const std::size_t ps = page_size();
    void* p = MAP_FAILED;
    std::string how;

    if (scheme == "rwx_plain") {
        p = ::mmap(nullptr, ps, PROT_READ | PROT_WRITE | PROT_EXEC, map_flags(0), -1, 0);
        if (p == MAP_FAILED) return done(Outcome::Refused, "mmap(read+write+execute): " + errno_text(errno));
        WriteCtx w{p};
        if (int s = run_caught(write_stub, &w)) {
            ::munmap(p, ps);
            return done(Outcome::Faulted, "writing the code raised signal " + std::to_string(s));
        }
        how = "plain read+write+execute mapping";
    } else if (scheme == "rw_then_rx") {
        p = ::mmap(nullptr, ps, PROT_READ | PROT_WRITE, map_flags(0), -1, 0);
        if (p == MAP_FAILED) return done(Outcome::Refused, "mmap(read+write): " + errno_text(errno));
        WriteCtx w{p};
        run_caught(write_stub, &w);
        if (::mprotect(p, ps, PROT_READ | PROT_EXEC) != 0) {
            const int e = errno;
            ::munmap(p, ps);
            return done(Outcome::Refused, "mprotect(read+execute): " + errno_text(e));
        }
        how = "read+write mapping, then mprotect to read+execute";
    } else if (scheme == "map_jit" || scheme == "map_jit_toggle") {
#ifndef MAP_JIT
        return done(Outcome::Skipped, "MAP_JIT does not exist on this system");
#else
        void (*toggle)(int) = nullptr;
        if (scheme == "map_jit_toggle") {
            toggle = reinterpret_cast<void (*)(int)>(::dlsym(RTLD_DEFAULT, "pthread_jit_write_protect_np"));
            if (!toggle) return done(Outcome::Skipped, "pthread_jit_write_protect_np is not in this system's libraries");
        }
        p = ::mmap(nullptr, ps, PROT_READ | PROT_WRITE | PROT_EXEC, map_flags(MAP_JIT), -1, 0);
        if (p == MAP_FAILED) return done(Outcome::Refused, "mmap(read+write+execute, MAP_JIT): " + errno_text(errno));
        WriteCtx w{p};
        if (toggle) toggle(0);  // this thread may write the JIT region
        const int s = run_caught(write_stub, &w);
        if (toggle) toggle(1);  // ... and may execute it
        if (s) {
            ::munmap(p, ps);
            return done(Outcome::Faulted, "writing into the MAP_JIT mapping raised signal " + std::to_string(s) +
                                              (toggle ? "" : " (a write toggle may be needed)"));
        }
        how = toggle ? "MAP_JIT mapping with pthread_jit_write_protect_np" : "MAP_JIT mapping";
#endif
    } else {
        return done(Outcome::Skipped, "unknown way");
    }

    flush_icache(p, sizeof kStub);
    const GuardedCall g = call_guarded(p);
    ::munmap(p, ps);
    if (g.faulted) return done(Outcome::Faulted, how + ": running the code raised signal " + std::to_string(g.signal));
    if (g.value != kStubResult) return done(Outcome::WrongResult, how + ": returned " + std::to_string(g.value));
    return done(Outcome::Ran, how + ": the generated code ran");
#endif
}

// ---- the safe probe
ProbeRow map_row(const char* key, const char* title, int prot, int extra) {
    const std::size_t ps = page_size();
    void* p = ::mmap(nullptr, ps, prot, map_flags(extra), -1, 0);
    if (p == MAP_FAILED) return {key, title, ProbeStatus::Refused, errno_text(errno)};
    ::munmap(p, ps);
    return {key, title, ProbeStatus::Ok, "allowed"};
}

ProbeRow hint_row(const char* key, const char* title, std::uint64_t addr, std::uint64_t size) {
    if (sizeof(void*) < 8) return {key, title, ProbeStatus::Info, "not applicable on a 32-bit build"};
    void* want = reinterpret_cast<void*>(static_cast<std::uintptr_t>(addr));
    void* p = ::mmap(want, static_cast<std::size_t>(size), PROT_NONE, map_flags(no_reserve()), -1, 0);
    if (p == MAP_FAILED) return {key, title, ProbeStatus::Refused, errno_text(errno)};
    const bool exact = p == want;
    const std::string where = hex(reinterpret_cast<std::uintptr_t>(p));
    ::munmap(p, static_cast<std::size_t>(size));
    if (exact) return {key, title, ProbeStatus::Ok, fmt_bytes(size) + " at " + hex(addr) + " are free"};
    return {key, title, ProbeStatus::Refused, "not available: the system placed the mapping at " + where + " instead"};
}

ProbeRow reserve_row() {
    const char* key = "reserve_max";
    const char* title = "Largest address-space reservation";
    if (sizeof(void*) < 8) return {key, title, ProbeStatus::Info, "not applicable on a 32-bit build"};
    std::uint64_t best = 0;
    int err = 0;
    for (int shift = 0; shift <= 9; ++shift) {  // 1 GiB ... 512 GiB
        const std::uint64_t size = (1ull << 30) << shift;
        void* p = ::mmap(nullptr, static_cast<std::size_t>(size), PROT_NONE, map_flags(no_reserve()), -1, 0);
        if (p == MAP_FAILED) {
            err = errno;
            break;
        }
        ::munmap(p, static_cast<std::size_t>(size));
        best = size;
    }
    if (best == 0) return {key, title, ProbeStatus::Refused, "not even 1 GiB: " + errno_text(err)};
    return {key, title, ProbeStatus::Info, err == 0 ? fmt_bytes(best) + " or more (PROT_NONE, nothing committed)" : fmt_bytes(best) + " (PROT_NONE, nothing committed)"};
}

ProbeRow code_signing_row() {
    const char* key = "code_signing";
    const char* title = "Code-signing flags of this process";
#if defined(__APPLE__)
    std::uint32_t f = 0;
    if (csops(getpid(), 0 /* CS_OPS_STATUS */, &f, sizeof f) != 0) return {key, title, ProbeStatus::Info, "csops failed: " + errno_text(errno)};
    static const struct {
        std::uint32_t bit;
        const char* name;
    } kNames[] = {{0x1, "valid"}, {0x2, "ad-hoc"}, {0x4, "get-task-allow"}, {0x100, "hard"}, {0x200, "kill"},
                  {0x800, "restrict"}, {0x1000, "enforcement"}, {0x4000, "entitlements-validated"}, {0x10000, "runtime"},
                  {0x20000, "linker-signed"}, {0x4000000, "platform-binary"}, {0x10000000, "debugged"},
                  {0x20000000, "signed"}, {0x40000000, "dev-code"}};
    std::string names;
    for (const auto& n : kNames)
        if (f & n.bit) names += (names.empty() ? "" : ", ") + std::string(n.name);
    return {key, title, ProbeStatus::Info, hex(f) + (names.empty() ? "" : ": " + names)};
#else
    return {key, title, ProbeStatus::Info, "not an Apple platform"};
#endif
}

}  // namespace

const char* outcome_name(ExecuteAttempt::Outcome o) { return kOutcomeNames[static_cast<int>(o)]; }

GuardedCall call_guarded(const void* code) {
    struct Ctx {
        const void* code;
        int value;
    } ctx{code, 0};
    GuardedCall r;
    const int sig = run_caught(
        [](void* c) {
            auto* x = static_cast<Ctx*>(c);
            int (*fn)() = nullptr;
            std::memcpy(&fn, &x->code, sizeof fn);
            x->value = fn();
        },
        &ctx);
    r.faulted = sig != 0;
    r.signal = sig;
    r.value = ctx.value;
    return r;
}

std::vector<ProbeRow> run_memory_probe() {
    std::vector<ProbeRow> rows;
    rows.push_back({"page_size", "Memory page size", ProbeStatus::Info, fmt_bytes(page_size())});
    rows.push_back(code_signing_row());
    rows.push_back(map_row("mmap_rw", "Read/write memory", PROT_READ | PROT_WRITE, 0));
    rows.push_back(map_row("mmap_rwx", "Read/write/execute memory (plain mmap)", PROT_READ | PROT_WRITE | PROT_EXEC, 0));
#ifdef MAP_JIT
    rows.push_back(map_row("mmap_jit", "Read/write/execute memory with MAP_JIT", PROT_READ | PROT_WRITE | PROT_EXEC, MAP_JIT));
#else
    rows.push_back({"mmap_jit", "Read/write/execute memory with MAP_JIT", ProbeStatus::Info, "MAP_JIT does not exist on this system"});
#endif
    {
        const std::size_t ps = page_size();
        void* p = ::mmap(nullptr, ps, PROT_READ | PROT_WRITE, map_flags(0), -1, 0);
        if (p == MAP_FAILED) {
            rows.push_back({"mprotect_rx", "Making memory executable (mprotect)", ProbeStatus::Refused, "no page to test: " + errno_text(errno)});
        } else {
            if (::mprotect(p, ps, PROT_READ | PROT_EXEC) == 0)
                rows.push_back({"mprotect_rx", "Making memory executable (mprotect)", ProbeStatus::Ok, "allowed (no code was run)"});
            else
                rows.push_back({"mprotect_rx", "Making memory executable (mprotect)", ProbeStatus::Refused, errno_text(errno)});
            ::munmap(p, ps);
        }
    }
    rows.push_back(reserve_row());
    rows.push_back(hint_row("hint_5g", "1 GiB of address space at 0x140000000", 0x140000000ull, 1ull << 30));
    rows.push_back(hint_row("hint_below_4g", "64 MiB of address space below 4 GiB", 0x10000000ull, 64ull << 20));
    return rows;
}

FileMemoryCost measure_file_memory(const std::string& dir, std::uint64_t bytes, const std::function<void(void*)>& use) {
    FileMemoryCost cost;
    const auto size = static_cast<std::size_t>(bytes);
    const auto written = [&](void* memory) {
        const std::int64_t before = footprint();
        std::memset(memory, 1, size);
        return footprint() - before;
    };
    void* const file = gta6rt::map_file_memory(dir, bytes);
    if (!file) {
        cost.error = errno_text(errno);
        return cost;
    }
    cost.file = cost.file_in_use = written(file);
    if (use) {
        const std::int64_t before = footprint();
        use(file);
        cost.file_in_use += footprint() - before;
    }
    ::munmap(file, size);
    void* const ordinary = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, map_flags(0), -1, 0);
    if (ordinary != MAP_FAILED) {
        cost.ordinary = written(ordinary);
        ::munmap(ordinary, size);
    }
    return cost;
}

std::vector<ExecuteAttempt> load_execute_results(const std::string& state_dir) {
    std::vector<ExecuteAttempt> v = read_results(state_dir);
    std::ifstream in(join(state_dir, kTryingFile));
    std::string scheme;
    if (in && std::getline(in, scheme) && !scheme.empty()) {
        in.close();
        upsert(v, {scheme, Outcome::KilledEarlier,
                   "the app ended while this way was running (a code-signing kill cannot be caught); it is not tried again"});
        write_results(state_dir, v);
        std::remove(join(state_dir, kTryingFile).c_str());
    }
    return v;
}

std::vector<ExecuteAttempt> run_execute_probe(const std::string& state_dir) {
    std::vector<ExecuteAttempt> results = load_execute_results(state_dir);
    for (const char* scheme : kSchemes) {
        bool killed = false;
        for (const auto& r : results)
            if (r.scheme == scheme && r.outcome == Outcome::KilledEarlier) killed = true;
        if (killed) continue;
        {
            std::ofstream marker(join(state_dir, kTryingFile), std::ios::trunc);
            marker << scheme << '\n';
        }
        ExecuteAttempt a = attempt(scheme);
        std::remove(join(state_dir, kTryingFile).c_str());
        upsert(results, std::move(a));
        write_results(state_dir, results);
    }
    return results;
}

void reset_execute_results(const std::string& state_dir) {
    std::remove(join(state_dir, kResultsFile).c_str());
    std::remove(join(state_dir, kTryingFile).c_str());
}

std::string format_report(const std::string& header, const std::vector<ProbeRow>& rows, const std::vector<ExecuteAttempt>& attempts) {
    std::ostringstream o;
    if (!header.empty()) o << header << "\n\n";
    o << "Memory checks (nothing was executed)\n";
    for (const auto& r : rows) {
        const char* tag = r.status == ProbeStatus::Ok ? "ok     " : r.status == ProbeStatus::Refused ? "refused" : "info   ";
        o << "  [" << tag << "] " << r.title << ": " << r.detail << "\n";
    }
    o << "\nCode execution test\n";
    if (attempts.empty()) o << "  not run\n";
    for (const auto& a : attempts) {
        std::string tag = outcome_name(a.outcome);
        tag.resize(14, ' ');
        o << "  [" << tag << "] " << a.scheme << ": " << a.detail << "\n";
    }
    return o.str();
}

}  // namespace via::app
