// The engine self-test, run on the device (or in the iOS Simulator): real x86-64 code, the bytes of ios_selftest_guest.inc,
// executed by FEXCore inside this very process, with the same call paths the title uses (host -> guest calls, guest -> host
// thunks, a host function that calls back into the guest). It is the smallest honest answer to "does the engine run here?":
//   - the JIT memory the system grants this process (a refusal is reported, FEX is not started on top of it);
//   - FEXCore initialisation, thread attach (the TEB), guest code registration;
//   - the cases of selftest_core.h, whose expected values were checked on real x86-64 hardware (tools/selftest_native_test.cpp);
//   - timings of the translated code.
// It starts no title, loads no game data and touches no window or GPU. It does not prove that GTA VI runs.
//
// A stage marker file (<state_dir>/selftest.marker) names the step being run. The system may end an app that asks for
// JIT memory it was not given (a code-signing kill cannot be caught); the next launch finds the marker and says which step
// that was, like the memory probe's execute test (ios/App/MemoryProbe.h).
//
// State left behind (the title may start afterwards, in the same process): FEX's context stays alive (gta6rt_isa_init is
// idempotent and the signal handlers are re-installed by it, see install_signals in isa/fexcore), the 64 KiB guest blob stays
// mapped (the registered guest-code range must never alias other memory), the thread's TEB is detached.
#include <TargetConditionals.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <gta6rt/isa.h>

#include "selftest_core.h"

// Not in the public SDK headers; the call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);

namespace {

using namespace gta6rt::selftest;

constexpr size_t kBlobRegion = 1u << 16;
constexpr size_t kScratchRegion = 1u << 14;
constexpr uint32_t kCsDebugged = 0x10000000;

#if TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
constexpr bool kDevice = true;
constexpr const char* kPlatform = "iOS device";
#elif TARGET_OS_SIMULATOR
constexpr bool kDevice = false;
constexpr const char* kPlatform = "iOS Simulator";
#else
constexpr bool kDevice = false;
constexpr const char* kPlatform = "macOS";
#endif

// ---- the stage marker -------------------------------------------------------------------------------------------------

class Marker {
public:
    explicit Marker(const char* dir) : verbose_(std::getenv("GTA6RT_SELFTEST_VERBOSE") != nullptr) {
        if (dir && *dir) {
            marker_ = std::string(dir) + "/selftest.marker";
            report_ = std::string(dir) + "/selftest.report";
        }
    }
    // GTA6RT_SELFTEST_VERBOSE (set by the CLI) also prints every stage as it starts, so a run that ends the process still shows how far it got.
    void stage(const std::string& name) const {
        if (verbose_) std::fprintf(stderr, "[selftest] %s\n", name.c_str());
        if (marker_.empty()) return;
        const int fd = ::open(marker_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) return;
        (void)!::write(fd, name.data(), name.size());
        ::close(fd);
    }
    void done(const std::string& report) const {
        if (marker_.empty()) return;
        ::unlink(marker_.c_str());
        const int fd = ::open(report_.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) return;
        (void)!::write(fd, report.data(), report.size());
        ::close(fd);
    }

private:
    bool verbose_ = false;
    std::string marker_, report_;
};

// ---- JIT memory ---------------------------------------------------------------------------------------------------------

struct JitCheck {
    bool ok = false;
    std::string detail;
};

// The mapping FEXCore will ask for (see ExecMapFlags in third_party/fex/.../AllocatorHooks.h): plain RWX on a device, MAP_JIT
// RWX in the Simulator (and on macOS). Only the mapping is tried here; no code is run on it.
JitCheck check_jit_memory() {
    const char* scheme = kDevice ? "plain RWX" : "MAP_JIT RWX";
    int flags = MAP_PRIVATE | MAP_ANON;
#ifdef MAP_JIT
    if (!kDevice) flags |= MAP_JIT;
#endif
    void* p = ::mmap(nullptr, 16384, PROT_READ | PROT_WRITE | PROT_EXEC, flags, -1, 0);
    JitCheck r;
    if (p == MAP_FAILED) {
        r.detail = strf("%s mapping refused by the system: errno %d (%s)", scheme, errno, std::strerror(errno));
        return r;
    }
    ::munmap(p, 16384);
    r.ok = true;
    r.detail = strf("%s mapping granted", scheme);
    return r;
}

// ---- the FEXCore runner -----------------------------------------------------------------------------------------------

struct FnName {
    uint32_t off;
    const char* name;
};
const FnName kFnNames[] = {
    {kGuestOff_st_add3, "st_add3"},         {kGuestOff_st_sum_to_n, "st_sum_to_n"}, {kGuestOff_st_fmuladd, "st_fmuladd"},
    {kGuestOff_st_bits, "st_bits"},         {kGuestOff_st_copy, "st_copy"},         {kGuestOff_st_cmpxchg, "st_cmpxchg"},
    {kGuestOff_st_xadd, "st_xadd"},         {kGuestOff_st_call_host, "st_call_host"}, {kGuestOff_st_vec, "st_vec"},
    {kGuestOff_st_fib, "st_fib"},           {kGuestOff_st_avx2, "st_avx2"},
};

class FexRunner final : public Runner {
public:
    explicit FexRunner(const Marker& marker) : marker_(marker) {}

    bool setup(std::string* why) {
        void* b = ::mmap(nullptr, kBlobRegion, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        void* s = ::mmap(nullptr, kScratchRegion, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (b == MAP_FAILED || s == MAP_FAILED) {
            *why = strf("cannot map memory for the guest code and data: errno %d (%s)", errno, std::strerror(errno));
            return false;
        }
        blob_ = static_cast<uint8_t*>(b);
        scratch_ = static_cast<uint8_t*>(s);
        std::memcpy(blob_, kSelfTestGuest, sizeof kSelfTestGuest);
        gta6rt_isa_register_guest_code(reinterpret_cast<gta6rt_gva>(blob_), kBlobRegion);
        gta6rt_thunk_desc d{};
        d.kind = GTA6RT_THUNK_FRAME;
        d.user = this;
        d.fn = reinterpret_cast<const void*>(&FexRunner::on_triple);
        d.debug_name = "selftest!triple_plus_one";
        if (gta6rt_status st = gta6rt_isa_make_thunk(&d, &triple_); st != GTA6RT_OK) {
            *why = strf("gta6rt_isa_make_thunk: %s", gta6rt_status_name(st));
            return false;
        }
        d.fn = reinterpret_cast<const void*>(&FexRunner::on_reenter);
        d.debug_name = "selftest!reenter";
        if (gta6rt_status st = gta6rt_isa_make_thunk(&d, &reenter_); st != GTA6RT_OK) {
            *why = strf("gta6rt_isa_make_thunk: %s", gta6rt_status_name(st));
            return false;
        }
        return true;
    }

    bool call(uint32_t off, const uint64_t* args, uint32_t n, uint32_t float_mask, GuestRet* out, std::string* err) override {
        const char* name = "?";
        for (const FnName& f : kFnNames)
            if (f.off == off) name = f.name;
        marker_.stage(strf("guest call %s (+%#x)", name, off));
        gta6rt_guest_args a{};
        for (uint32_t i = 0; i < n && i < 16; ++i) a.args[i] = args[i];
        a.count = n;
        a.float_mask = float_mask;
        gta6rt_guest_ret r{};
        const gta6rt_status st = gta6rt_isa_call_guest(reinterpret_cast<gta6rt_gva>(blob_) + off, &a, &r);
        if (st != GTA6RT_OK) {
            *err = strf("gta6rt_isa_call_guest(%s) returned %s", name, gta6rt_status_name(st));
            return false;
        }
        out->rax = r.rax;
        out->xmm0 = r.xmm0_lo;
        return true;
    }
    uint64_t host_triple_plus_one() override { return triple_; }
    uint64_t host_reenter() override { return reenter_; }
    uint8_t* scratch() override { return scratch_; }
    bool avx2() override { return (gta6rt_isa_host_features() & GTA6RT_CPUID_AVX2) != 0; }
    double now_ms() override { return static_cast<double>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6; }

private:
    // x -> 3x + 1. On a Win64 call the return address sits at rsp and rsp + 8 is 16-byte aligned, so rsp % 16 == 8 here; a
    // wrong alignment is reported as a wrong result.
    static void on_triple(gta6rt_guest_frame* f, void*) {
        f->rax = (f->rsp & 15) == 8 ? f->rcx * 3 + 1 : 0xBAD0000000000000ull | (f->rsp & 15);
    }
    // Calls st_add3(1, 2, 3) from inside a guest call: the host re-enters the guest on the same thread.
    static void on_reenter(gta6rt_guest_frame* f, void* user) {
        auto* self = static_cast<FexRunner*>(user);
        gta6rt_guest_args a{};
        a.args[0] = 1;
        a.args[1] = 2;
        a.args[2] = 3;
        a.count = 3;
        gta6rt_guest_ret r{};
        const gta6rt_status st =
            gta6rt_isa_call_guest(reinterpret_cast<gta6rt_gva>(self->blob_) + kGuestOff_st_add3, &a, &r);
        f->rax = st == GTA6RT_OK ? r.rax : 0xBAD0000000000000ull | static_cast<uint32_t>(st);
    }

    const Marker& marker_;
    uint8_t* blob_ = nullptr;
    uint8_t* scratch_ = nullptr;
    gta6rt_gva triple_ = 0, reenter_ = 0;
};

// ---- the run ------------------------------------------------------------------------------------------------------------

struct Job {
    const char* state_dir = nullptr;
    int code = 2;
    std::string text;
};

// A zeroed PEB for the self-test's thread. It lives forever (static), so the pointer the ISA layer keeps can never dangle;
// the title replaces it with its own through gta6rt_isa_set_peb.
alignas(4096) uint8_t g_peb[4096];

void* run_on_thread(void* p) {
    Job& job = *static_cast<Job*>(p);
    const Marker mk(job.state_dir);
    std::string out;
    auto finish = [&](int code) {
        job.code = code;
        job.text = out;
        mk.done(out);
    };

    out += "GTA VI Port engine self-test\n";
    out += strf("platform: %s, page %ld bytes\n", kPlatform, static_cast<long>(sysconf(_SC_PAGESIZE)));
    uint32_t cs = 0;
    const bool have_cs = csops(getpid(), 0, &cs, sizeof cs) == 0;
    out += have_cs ? strf("code signing flags: %#x, being debugged: %s\n", cs, (cs & kCsDebugged) ? "yes" : "no")
                   : std::string("code signing flags: unreadable\n");

    mk.stage("JIT memory check");
    const JitCheck jit = check_jit_memory();
    out += strf("JIT memory: %s\n", jit.detail.c_str());
    if (!jit.ok) {
        out += "result: FEXCore was not started, it cannot translate code without executable memory\n";
        if (kDevice)
            out += "hint: iOS grants this only to a process that is being debugged; start the app through a JIT-enabling tool\n";
        finish(2);
        return nullptr;
    }

    mk.stage("gta6rt_isa_init (FEXCore context)");
    const double t0 = static_cast<double>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6;
    gta6rt_isa_config cfg{};  // exactly what host/src/main.cpp passes
    if (const gta6rt_status st = gta6rt_isa_init(&cfg); st != GTA6RT_OK) {
        out += strf("gta6rt_isa_init: %s\nresult: the engine did not start\n", gta6rt_status_name(st));
        finish(2);
        return nullptr;
    }
    out += strf("backend: %s, init %.1f ms\n", gta6rt_isa_backend_name(),
                static_cast<double>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e6 - t0);

    mk.stage("thread attach (TEB)");
    gta6rt_isa_set_peb(g_peb);
    gta6rt_teb_desc desc{};
    void* teb = nullptr;
    if (const gta6rt_status st = gta6rt_isa_thread_attach(&desc, &teb); st != GTA6RT_OK) {
        out += strf("gta6rt_isa_thread_attach: %s\nresult: the engine did not start\n", gta6rt_status_name(st));
        finish(2);
        return nullptr;
    }

    mk.stage("guest code setup");
    FexRunner runner(mk);
    std::string why;
    if (!runner.setup(&why)) {
        out += strf("setup: %s\nresult: the engine did not start\n", why.c_str());
        gta6rt_isa_thread_detach();
        finish(2);
        return nullptr;
    }

    const Report rep = run_cases(runner);
    out += format_report(rep);
    gta6rt_isa_thread_detach();
    finish(rep.ok() ? 0 : 1);
    return nullptr;
}

}  // namespace

// 0: every case passed. 1: a case failed (the report says which). 2: the engine could not start (the report says why).
// -1: bad arguments. `state_dir` may be null (no marker, no report file). The report is NUL-terminated and cut to `capacity`.
extern "C" int gta6rt_engine_selftest(const char* state_dir, char* report, size_t capacity) {
    if (!report || capacity == 0) return -1;
    report[0] = '\0';
    Job job;
    job.state_dir = state_dir;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);  // the title's /STACK; the ISA layer splits it between host and guest
    pthread_t th;
    const int err = pthread_create(&th, &attr, run_on_thread, &job);
    pthread_attr_destroy(&attr);
    if (err != 0) {
        std::snprintf(report, capacity, "cannot start the self-test thread: error %d\n", err);
        return 2;
    }
    pthread_join(th, nullptr);
    std::snprintf(report, capacity, "%s", job.text.c_str());
    return job.code;
}
