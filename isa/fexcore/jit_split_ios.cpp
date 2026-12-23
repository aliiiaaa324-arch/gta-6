// The split JIT arena on iOS: the platform side of isa/fexcore/jit_arena.h, the debugger protocol, the hooks that give FEXCore its
// executable memory out of the arena, and the C API of include/gta6rt/ios_jit.h.
//
// Two ways to make the same two mappings:
//   SPLIT          an iPhone with TXM. The pages that run code are prepared through the debug connection (StikDebug's universal.js
//                  script, jit_brk_ios.S), in this order:
//                  map the pages, make a second mapping of them, have the debugger prepare the run view, only then make the first
//                  mapping writable, detach. Not run on a phone yet.
//   SPLIT_STANDIN  the iOS Simulator's stand-in: the same mappings, the debugger steps left out (the Mac kernel under the Simulator does
//                  not need them; CI measured that it runs code through such a second mapping, tools/ios/split_view_probe.c). It
//                  exists so that everything else (allocation, the write path through FEXCore, linking, backpatching) is exercised in
//                  CI with direct stores into the run view being faults.
#include <TargetConditionals.h>

#if TARGET_OS_IPHONE

#include <errno.h>
#include <fcntl.h>
#include <libkern/OSCacheControl.h>
#include <mach/mach.h>
#include <mach/vm_map.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#include <FEXCore/Utils/AllocatorHooks.h>
#include <FEXCore/Utils/SplitJIT.h>
#include <gta6rt/ios_jit.h>

#include "fexcore_internal.h"
#include "jit_arena.h"

// Not in the public SDK headers; the call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);

// jit_brk_ios.S
extern "C" void* gta6rt_jit26_prepare_region(void* addr, size_t len);
extern "C" void gta6rt_jit26_detach(void);

namespace {

using namespace gta6rt::fex::jit;

constexpr uint32_t kCsDebugged = 0x10000000;
constexpr uint32_t kDefaultArenaMiB = 256;
constexpr uint32_t kMinArenaMiB = 72;
constexpr uint32_t kMaxArenaMiB = 2048;
constexpr unsigned kBuffersPerArena = 3;  // the current code buffer, the one that replaces it, and one that a thread has not left yet
constexpr unsigned kRoomTimeoutMs = 10000;
constexpr uint64_t kDebuggerAddressLimit = 1ull << 36;  // what StikDebug's universal.js can name (see map())

// These live until the process ends and are never destroyed. FEXCore gives its code buffers back from the destructors of its own statics
// (through the munmap hook, which asks the arena), and those can run after the destructors of this file's statics: a destroyed mutex
// answers EINVAL and std::mutex throws. The first CI run of the split arena showed exactly that: all 18 self-test cases passed, then the
// process aborted at exit ("mutex lock failed: Invalid argument").
std::mutex& g_mu = *new std::mutex;  // guards g, g_state_dir
gta6rt_ios_jit_status& g = *new gta6rt_ios_jit_status();
std::string& g_state_dir = *new std::string;
Arena& g_arena = *new Arena;
uint64_t g_code_buffer_bytes = 0;

bool cs_debugged() {
    uint32_t flags = 0;
    if (csops(getpid(), 0 /* CS_OPS_STATUS */, &flags, sizeof flags) != 0) return false;
    return (flags & kCsDebugged) != 0;
}

#ifndef P_TRACED
#define P_TRACED 0x00000800
#endif

// Whether a debugger is attached to this process right now (the kernel marks a process that a debugger has attached to as traced). The
// code-signing flag cannot say it: CS_DEBUGGED stays set after the debugger has gone, and the break instruction of the protocol ends a
// process that has no debugger, so it is only executed when both hold.
bool being_traced() {
    int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(getpid())};
    struct kinfo_proc info;
    std::memset(&info, 0, sizeof info);
    size_t size = sizeof info;
    if (::sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return false;
    return (info.kp_proc.p_flag & P_TRACED) != 0;
}

bool debugger_attached_now() {
    return cs_debugged() && being_traced();
}

uint64_t now_millis() {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000ull;
}

std::string strf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
std::string strf(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}

void copy_str(char* dst, size_t cap, const std::string& s) {
    std::snprintf(dst, cap, "%s", s.c_str());
}

// ---- the first-run marker ----------------------------------------------------------------------------------------------

// Whether the pages the debugger prepared really run cannot be known before they are run, and a refusal is the system ending the
// process (a code-signing kill cannot be caught). So the probe leaves a marker file first and removes it after; the next launch
// that finds it knows the last run ended inside the probe, and says so.
std::string marker_path_locked() {
    return g_state_dir.empty() ? std::string() : g_state_dir + "/jit_probe.marker";
}

std::string marker_path() {
    std::lock_guard<std::mutex> lk(g_mu);
    return marker_path_locked();
}

void marker_set() {
    const std::string p = marker_path();
    if (p.empty()) return;
    const int fd = ::open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    static const char kText[] = "first run of a function through the run view of the JIT arena\n";
    (void)!::write(fd, kText, sizeof kText - 1);
    ::fsync(fd);
    ::close(fd);
}

void marker_clear() {
    const std::string p = marker_path();
    if (!p.empty()) ::unlink(p.c_str());
}

// ---- log and state -----------------------------------------------------------------------------------------------------

void log_line_locked(const std::string& line) {
    const size_t used = std::strlen(g.log);
    if (used + line.size() + 2 >= sizeof g.log) return;
    std::snprintf(g.log + used, sizeof g.log - used, "%s%s", used ? "\n" : "", line.c_str());
}

void log_line(const std::string& line) {
    std::lock_guard<std::mutex> lk(g_mu);
    log_line_locked(line);
    copy_str(g.message, sizeof g.message, line);
}

void set_state(int32_t state, int32_t stage) {
    std::lock_guard<std::mutex> lk(g_mu);
    g.state = state;
    g.stage = stage;
}

// ---- FEXCore's executable memory comes out of the arena ------------------------------------------------------------------

void* arena_mmap(void* addr, size_t len, int prot, int flags, int fd, off_t off) {
    if (prot & PROT_EXEC) {
        if (addr || (flags & MAP_FIXED) || fd != -1 || !len) {
            errno = EINVAL;
            return MAP_FAILED;
        }
        const uint64_t t0 = now_millis();
        gta6rt::fex::code_handover().wait_for_room([&] { return g_arena.stats().largest_free >= len; }, kRoomTimeoutMs);
        void* p = g_arena.allocate(len);
        const Arena::Stats st = g_arena.stats();
        std::fprintf(stderr, "[isa] %s%zu KiB of code memory after %llu ms: %zu of %zu KiB in use, %zu pieces\n", p ? "" : "FATAL: no room for ",
                     len >> 10, static_cast<unsigned long long>(now_millis() - t0), st.used >> 10, st.size >> 10, st.live);
        if (!p) {
            errno = ENOMEM;
            return MAP_FAILED;
        }
        return p;
    }
    return ::mmap(addr, len, prot, flags, fd, off);
}

int arena_munmap(void* addr, size_t len) {
    if (g_arena.contains(addr)) {
        if (g_arena.release(addr, len)) return 0;
        errno = EINVAL;
        return -1;
    }
    return ::munmap(addr, len);
}

// ---- the platform ------------------------------------------------------------------------------------------------------------

class IosPlatform final : public Platform {
public:
    IosPlatform(bool standin, size_t code_buffer_bytes) : standin_(standin), code_buffer_bytes_(code_buffer_bytes) {}

    bool debugger_attached() override {
        const bool d = debugger_attached_now();
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g.debugged = cs_debugged() ? 1 : 0;
            g.attached = d ? 1 : 0;
            if (d && g.state == GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER) g.state = GTA6RT_JIT_STATE_WORKING;
        }
        return d;
    }

    void pause_ms(unsigned ms) override { ::usleep(ms * 1000u); }

    bool map(size_t bytes, std::string& error) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::Map));
        bytes_ = bytes;
        // The first mapping becomes the write view. On a phone it starts read+execute, as in the public description of the
        // protocol (it is made writable only after the debugger has prepared the run view); the Simulator's Mac kernel is not asked
        // for anything it was not measured to accept (tools/ios/split_view_probe.c, variant 1: plain read+write first).
        const int first_prot = standin_ ? (PROT_READ | PROT_WRITE) : (PROT_READ | PROT_EXEC);
        void* first = ::mmap(nullptr, bytes, first_prot, MAP_ANON | MAP_PRIVATE, -1, 0);
        if (first == MAP_FAILED) {
            error = strf("mmap of %zu MiB failed: errno %d (%s)", bytes >> 20, errno, std::strerror(errno));
            return false;
        }
        vm_address_t alias = 0;
        vm_prot_t cur = 0, max = 0;
        kern_return_t kr = vm_remap(mach_task_self(), &alias, bytes, 0, VM_FLAGS_ANYWHERE, mach_task_self(), reinterpret_cast<vm_address_t>(first),
                                    FALSE, &cur, &max, VM_INHERIT_NONE);
        if (kr != KERN_SUCCESS) {
            error = strf("vm_remap of the pages failed: %d (%s)", kr, mach_error_string(kr));
            ::munmap(first, bytes);
            return false;
        }
        kr = vm_protect(mach_task_self(), alias, bytes, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
        if (kr != KERN_SUCCESS) {
            error = strf("vm_protect of the run view (read+execute) failed: %d (%s)", kr, mach_error_string(kr));
            vm_deallocate(mach_task_self(), alias, bytes);
            ::munmap(first, bytes);
            return false;
        }
        // StikDebug's script can address only 36 bits of the run view: it writes the page address as nine hex digits (JSDebugSupport.swift,
        // fillAddress) and reads registers as five bytes. A run view that ends above 64 GiB would be prepared at the wrong pages, one byte
        // written into whatever lives at the cut-off address. iOS places an ordinary mapping far below that, so this is a guard, not an
        // expected case. The write view is never named to the debugger and has no such limit.
        if (!standin_ && static_cast<uint64_t>(alias) + bytes > kDebuggerAddressLimit) {
            error = strf("the run view was placed at %p, above the 64 GiB the debugger's script can address: restart the app and prepare the JIT first",
                         reinterpret_cast<void*>(alias));
            vm_deallocate(mach_task_self(), alias, bytes);
            ::munmap(first, bytes);
            return false;
        }
        write_ = static_cast<uint8_t*>(first);
        run_ = reinterpret_cast<uint8_t*>(alias);
        log_line(strf("mapped %zu MiB twice: run view %p (read+execute), write view %p", bytes >> 20, static_cast<void*>(run_), static_cast<void*>(write_)));
        return true;
    }

    bool prepare(size_t bytes, std::string& error) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::Prepare));
        if (standin_) {
            log_line("stand-in: no debugger, nothing to prepare");
            return true;
        }
        if (!being_traced()) {  // checked right before the break instruction: without a debugger it ends the process
            error = "the debugger went away before it was asked to prepare the pages";
            return false;
        }
        log_line(strf("asking the debugger to prepare %zu MiB (one byte per 16 KiB page)", bytes >> 20));
        const uint64_t t0 = now_millis();
        void* r = gta6rt_jit26_prepare_region(run_, bytes);
        const uint64_t ms = now_millis() - t0;
        {
            std::lock_guard<std::mutex> lk(g_mu);
            g.prepare_millis = ms;
        }
        // universal.js leaves the start address in x0 (it puts it there itself, after stepping over the break). Anything else is not that
        // script. A script that does not know the break immediate 0xf00d (StikDebug's legacy.js, maciOS.js, Geode.js) does not answer at all:
        // it never lets the process go on, so this call does not return; the app's card says so after 90 s.
        if (r != static_cast<void*>(run_)) {
            error = strf("the debugger answered %p, not the address of the pages: it is not running the universal.js script", r);
            return false;
        }
        log_line(strf("the debugger prepared the pages in %llu ms", static_cast<unsigned long long>(ms)));
        return true;
    }

    bool make_writable(std::string& error) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::MakeWritable));
        const kern_return_t kr = vm_protect(mach_task_self(), reinterpret_cast<vm_address_t>(write_), bytes_, FALSE, VM_PROT_READ | VM_PROT_WRITE);
        if (kr != KERN_SUCCESS) {
            error = strf("vm_protect of the write view (read+write) failed: %d (%s)", kr, mach_error_string(kr));
            return false;
        }
        return true;
    }

    bool detach(std::string&) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::Detach));
        if (standin_) return true;
        if (!being_traced()) {  // nothing left to detach from; a break instruction now would end the process
            log_line("the debugger had already gone");
            return true;
        }
        gta6rt_jit26_detach();
        log_line("told the debugger it may detach");
        return true;
    }

    bool probe(std::string& error) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::Probe));
        using Fn = int (*)();
        static const uint32_t k42[] = {0x52800540u /* mov w0, #42 */, 0xD65F03C0u /* ret */};
        static const uint32_t k99[] = {0x52800C60u /* mov w0, #99 */, 0xD65F03C0u /* ret */};
        marker_set();  // the first run below may end the process; the next launch reports it
        std::memcpy(write_, k42, sizeof k42);
        sys_icache_invalidate(run_, sizeof k42);
        const int first = reinterpret_cast<Fn>(run_)();
        std::memcpy(write_, k99, sizeof k99);  // rewritten through the write view, run through the run view
        sys_icache_invalidate(run_, sizeof k99);
        const int second = reinterpret_cast<Fn>(run_)();
        marker_clear();
        if (first != 42 || second != 99) {
            error = strf("a function written through the write view returned %d and %d through the run view, not 42 and 99", first, second);
            return false;
        }
        log_line("a function written through the write view ran through the run view, twice, with a rewrite in between");
        return true;
    }

    bool install(std::string& error) override {
        set_state(GTA6RT_JIT_STATE_WORKING, static_cast<int32_t>(Stage::Install));
        if (gta6rt::fex::context()) {
            error = "FEXCore already started with another kind of code memory";
            return false;
        }
        g_arena.assign(run_, write_, bytes_);
        g_code_buffer_bytes = code_buffer_bytes_;
        auto& split = FEXCore::Allocator::SplitJIT;
        split.RunBase = reinterpret_cast<uintptr_t>(run_);
        split.Size = bytes_;
        split.WriteDelta = g_arena.write_delta();
        split.CodeBufferBytes = code_buffer_bytes_;
        FEXCore::Allocator::mmap = &arena_mmap;
        FEXCore::Allocator::munmap = &arena_munmap;
        log_line(strf("FEXCore's executable memory now comes from the arena: code buffers of %zu MiB", code_buffer_bytes_ >> 20));
        return true;
    }

    void unmap() override {
        if (run_) vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(run_), bytes_);
        if (write_) ::munmap(write_, bytes_);
        run_ = write_ = nullptr;
    }

    void note(const std::string& line) override { log_line(line); }

private:
    bool standin_;
    size_t code_buffer_bytes_;
    size_t bytes_ = 0;
    uint8_t* run_ = nullptr;
    uint8_t* write_ = nullptr;
};

}  // namespace

// ---- C API -------------------------------------------------------------------------------------------------------------------

using namespace gta6rt::fex::jit;

extern "C" {

void gta6rt_ios_jit_set_state_dir(const char* dir) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_state_dir = dir ? dir : "";
    const std::string p = marker_path_locked();
    if (!p.empty() && ::access(p.c_str(), F_OK) == 0) {
        g.previous_probe_killed = 1;  // reported until the next probe finishes
        ::unlink(p.c_str());
    }
}

int gta6rt_ios_jit_debugger_attached(void) {
    return debugger_attached_now() ? 1 : 0;
}

int gta6rt_ios_jit_acquire(int mode, uint32_t arena_mib, uint32_t wait_for_debugger_ms) {
    if (mode == GTA6RT_JIT_MODE_UNIFIED) {
        std::lock_guard<std::mutex> lk(g_mu);
        g.mode = mode;
        return GTA6RT_JIT_OK;
    }
    if (mode != GTA6RT_JIT_MODE_SPLIT && mode != GTA6RT_JIT_MODE_SPLIT_STANDIN) return GTA6RT_JIT_E_ARGS;
#if TARGET_OS_SIMULATOR
    if (mode == GTA6RT_JIT_MODE_SPLIT) {
        std::lock_guard<std::mutex> lk(g_mu);
        copy_str(g.message, sizeof g.message, "the debugger protocol exists only on a phone; the Simulator uses the stand-in");
        return GTA6RT_JIT_E_UNSUPPORTED;
    }
#endif
    if (arena_mib == 0) arena_mib = kDefaultArenaMiB;
    if (arena_mib < kMinArenaMiB || arena_mib > kMaxArenaMiB) return GTA6RT_JIT_E_ARGS;
    const size_t arena_bytes = static_cast<size_t>(arena_mib) << 20;
    const size_t code_buffer = code_buffer_bytes_for(arena_bytes, kBuffersPerArena);
    if (!code_buffer) return GTA6RT_JIT_E_ARGS;

    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (g.state == GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER || g.state == GTA6RT_JIT_STATE_WORKING || g.state == GTA6RT_JIT_STATE_READY) return GTA6RT_JIT_E_BUSY;
        if (gta6rt::fex::context()) {
            copy_str(g.message, sizeof g.message, "the engine already started with an ordinary code mapping: restart the app, then prepare the JIT first");
            return GTA6RT_JIT_E_TOO_LATE;
        }
        const int32_t previous_killed = g.previous_probe_killed;
        std::memset(&g, 0, sizeof g);
        g.previous_probe_killed = previous_killed;
        g.mode = mode;
        g.arena_bytes = arena_bytes;
        g.code_buffer_bytes = code_buffer;
        g.state = mode == GTA6RT_JIT_MODE_SPLIT ? GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER : GTA6RT_JIT_STATE_WORKING;
        g.stage = static_cast<int32_t>(Stage::Debugger);
    }

    IosPlatform platform(mode == GTA6RT_JIT_MODE_SPLIT_STANDIN, code_buffer);
    Options options;
    options.arena_bytes = arena_bytes;
    options.need_debugger = mode == GTA6RT_JIT_MODE_SPLIT;
    options.wait_for_debugger_ms = wait_for_debugger_ms;
    options.poll_ms = 100;
    const Report report = acquire(platform, options);

    std::lock_guard<std::mutex> lk(g_mu);
    if (report.ok) {
        g.state = GTA6RT_JIT_STATE_READY;
        g.stage = static_cast<int32_t>(Stage::Ready);
        g.previous_probe_killed = 0;
        copy_str(g.message, sizeof g.message, "ready");
        return GTA6RT_JIT_OK;
    }
    g.state = GTA6RT_JIT_STATE_FAILED;
    g.stage = static_cast<int32_t>(report.failed_at);
    copy_str(g.message, sizeof g.message, report.error);
    return GTA6RT_JIT_E_FAILED;
}

void gta6rt_ios_jit_status_get(gta6rt_ios_jit_status* out) {
    if (!out) return;
    const bool debugged = cs_debugged();
    const bool traced = being_traced();
    std::lock_guard<std::mutex> lk(g_mu);
    *out = g;
    out->debugged = debugged ? 1 : 0;
    out->attached = (debugged && traced) ? 1 : 0;
    if (g.state == GTA6RT_JIT_STATE_READY) {
        const Arena::Stats st = g_arena.stats();
        out->arena_bytes = st.size;
        out->used_bytes = st.used;
        out->peak_bytes = st.peak;
        out->largest_free_bytes = st.largest_free;
        out->live_allocations = st.live;
        out->refused_allocations = st.refused;
    }
}

}  // extern "C"

#else  // not iOS: the C API exists so that a shared caller links, and says it is not there

#include <cstring>

#include <gta6rt/ios_jit.h>

extern "C" {
void gta6rt_ios_jit_set_state_dir(const char*) {}
int gta6rt_ios_jit_debugger_attached(void) { return 0; }
int gta6rt_ios_jit_acquire(int mode, uint32_t, uint32_t) { return mode == GTA6RT_JIT_MODE_UNIFIED ? GTA6RT_JIT_OK : GTA6RT_JIT_E_UNSUPPORTED; }
void gta6rt_ios_jit_status_get(gta6rt_ios_jit_status* out) {
    if (out) std::memset(out, 0, sizeof *out);
}
}

#endif
