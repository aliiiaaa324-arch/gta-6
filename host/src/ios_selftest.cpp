// The engine self-test, run on the device (or in the iOS Simulator): real x86-64 code, the bytes of ios_selftest_guest.inc,
// executed by FEXCore inside this very process, with the same call paths the title uses (host -> guest calls, guest -> host
// thunks, a host function that calls back into the guest). It is the smallest honest answer to "does the engine run here?":
//   - the JIT memory the system grants this process (a refusal is reported, FEX is not started on top of it): on a phone with TXM
//     that is the split arena the app prepared before this call (include/gta6rt/ios_jit.h), anywhere else one writable and
//     executable mapping;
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

#include <gta6rt/ios_jit.h>
#include <gta6rt/isa.h>
#include <gta6rt/seh.h>

#include "selftest_core.h"

// Not in the public SDK headers; the call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);

// A function of ours that the title is handed as it is. Not static: the engine asks the symbol table whether a function begins there.
extern "C" __attribute__((noinline, used)) uint64_t gta6rt_selftest_four(uint64_t, uint64_t b, uint64_t c, uint64_t d) { return b * 100 + c * 10 + d; }

namespace {

using namespace gta6rt::selftest;

constexpr size_t kBlobRegion = 1u << 16;
constexpr size_t kScratchRegion = 1u << 14;
constexpr uint32_t kCsDebugged = 0x10000000;
constexpr uint32_t kSehTableOff = 0x4000;  // RUNTIME_FUNCTION array inside the blob region
constexpr uint32_t kSehInfoOff = 0x4100;   // UNWIND_INFO records
constexpr uint32_t kSehJumpOff = 0x3ff0;   // the jump to __C_specific_handler, as an image has it for each function it imports
static_assert(kGuestOff_st_seh_end < kSehJumpOff && sizeof kSelfTestGuest <= kSehJumpOff, "the unwind records must not overlap the code");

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

// What the arena of a phone with TXM has become, in words (the app asks for it before the self-test, ios/App/EngineBridge.mm).
std::string arena_text(const gta6rt_ios_jit_status& st) {
    return strf("split arena of %llu MiB (%s), code buffers of %llu MiB: FEXCore writes through one mapping, the code runs through the other",
                static_cast<unsigned long long>(st.arena_bytes >> 20),
                st.mode == GTA6RT_JIT_MODE_SPLIT ? "pages prepared by the debugger" : "simulator stand-in without a debugger",
                static_cast<unsigned long long>(st.code_buffer_bytes >> 20));
}

// The mapping FEXCore will ask for (see ExecMapFlags in third_party/fex/.../AllocatorHooks.h): plain RWX on a device, MAP_JIT
// RWX in the Simulator (and on macOS). Only the mapping is tried here; no code is run on it. When the split arena was asked for
// (gta6rt_ios_jit_acquire) the answer is the arena's state instead: FEXCore must not start on a plain mapping then.
JitCheck check_jit_memory() {
    gta6rt_ios_jit_status st;
    gta6rt_ios_jit_status_get(&st);
    if (st.state == GTA6RT_JIT_STATE_READY) {
        JitCheck r;
        r.ok = true;
        r.detail = arena_text(st);
        return r;
    }
    if (st.state == GTA6RT_JIT_STATE_FAILED || st.state == GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER || st.state == GTA6RT_JIT_STATE_WORKING) {
        JitCheck r;
        r.detail = st.state == GTA6RT_JIT_STATE_FAILED ? strf("the split arena could not be prepared (stage %d): %s", st.stage, st.message)
                                                       : std::string("the split arena is still being prepared");
        return r;
    }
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
    {kGuestOff_st_seh_handler, "st_seh_handler"},     {kGuestOff_st_seh_finally, "st_seh_finally"},
    {kGuestOff_st_seh_veh, "st_seh_veh"},             {kGuestOff_st_seh_catch, "st_seh_catch"},
    {kGuestOff_st_seh_catch_land, "st_seh_catch_land"}, {kGuestOff_st_seh_mid, "st_seh_mid"},
    {kGuestOff_st_seh_fault, "st_seh_fault"},         {kGuestOff_st_seh_fault_land, "st_seh_fault_land"},
    {kGuestOff_st_seh_veh_call, "st_seh_veh_call"},   {kGuestOff_st_seh_loop, "st_seh_loop"},
    {kGuestOff_st_seh_filter, "st_seh_filter"},       {kGuestOff_st_seh_leave, "st_seh_leave"},
    {kGuestOff_st_seh_try, "st_seh_try"},             {kGuestOff_st_seh_try_begin, "st_seh_try_begin"},
    {kGuestOff_st_seh_try_end, "st_seh_try_end"},     {kGuestOff_st_seh_try_land, "st_seh_try_land"},
    {kGuestOff_st_seh_try_finally, "st_seh_try_finally"}, {kGuestOff_st_seh_try_finally_begin, "st_seh_try_finally_begin"},
    {kGuestOff_st_seh_try_finally_end, "st_seh_try_finally_end"},
    {kGuestOff_st_seh_end, "st_seh_end"},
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
    // Host code calls an entry made for the title, and a function of the title's, as if they were its own: the translator has to answer.
    void run_host_call_cases(Report& rep) {
        using Three = uint64_t (*)(uint64_t, uint64_t, uint64_t);
        marker_.stage("host code calls the title's entries");
        const auto one = [&](const char* name, gta6rt_gva at, uint64_t want) {
            uint64_t sum = 0;
            for (int i = 0; i < 100; ++i) sum += reinterpret_cast<Three>(at)(5, 6, 7);
            CaseResult cr;
            cr.name = name;
            cr.status = sum == want * 100 ? Status::Pass : Status::Fail;
            if (sum != want * 100) cr.detail = strf("100 calls gave %#llx, want %#llx", static_cast<unsigned long long>(sum), static_cast<unsigned long long>(want * 100));
            rep.cases.push_back(std::move(cr));
        };
        one("host call: a method made for the title", triple_, 3 * 5 + 1);
        one("host call: one that calls the title again", reenter_, 1 + 2 * 2 + 4 * 3);
        one("host call: a function of the title's", reinterpret_cast<gta6rt_gva>(blob_) + kGuestOff_st_add3, 5 + 2 * 6 + 4 * 7);
    }
    // ---- structured exception handling (seh/ on FEXCore) --------------------------------------------------------------------
    // The blob's st_seh_* functions are the compiled form of __try/__except/__finally; their RUNTIME_FUNCTION and UNWIND_INFO
    // records are made here, inside the blob's own region (RVAs relative to it), and registered like a loader does for an image.
    bool setup_seh(std::string* why) {
        if (gta6rt_status st = gta6rt_seh_init(GTA6RT_SEH_DISPATCH); st != GTA6RT_OK) {
            *why = strf("gta6rt_seh_init: %s", gta6rt_status_name(st));
            return false;
        }
        const gta6rt_seh_frame_export* ex = nullptr;
        const uint32_t n = gta6rt_seh_frame_exports(&ex);
        for (uint32_t i = 0; i < n; ++i) {
            gta6rt_gva* const to = std::strcmp(ex[i].name, "RaiseException") == 0 ? &raise_ : std::strcmp(ex[i].name, "RtlUnwindEx") == 0 ? &unwind_ex_
                                 : std::strcmp(ex[i].name, "__C_specific_handler") == 0 ? &c_handler_ : nullptr;
            if (!to) continue;
            gta6rt_thunk_desc d{};
            d.kind = GTA6RT_THUNK_FRAME;
            d.fn = reinterpret_cast<const void*>(ex[i].fn);
            d.debug_name = ex[i].name;
            if (gta6rt_status st = gta6rt_isa_make_thunk(&d, to); st != GTA6RT_OK) {
                *why = strf("gta6rt_isa_make_thunk(%s): %s", ex[i].name, gta6rt_status_name(st));
                return false;
            }
        }
        if (!raise_ || !unwind_ex_ || !c_handler_) {
            *why = "seh offers no RaiseException / RtlUnwindEx / __C_specific_handler frame export";
            return false;
        }
        tbl_ = reinterpret_cast<uint64_t*>(scratch_ + 2048);
        const uint64_t base = reinterpret_cast<uint64_t>(blob_);
        uint8_t* cur = blob_ + kSehInfoOff;
        auto put32 = [](uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); };
        // UNWIND_INFO of a function that is `sub rsp, size` and nothing else, optionally with a language handler and its data.
        auto info = [&](uint8_t flags, unsigned size, uint32_t handler_off, std::initializer_list<uint64_t> data) -> uint32_t {
            uint8_t* p = cur;
            std::memset(p, 0, 64);
            p[0] = static_cast<uint8_t>(1 | (flags << 3));  // version 1
            p[1] = 4;                                       // the prolog is the 4 bytes of `sub rsp, imm8`
            p[2] = 1;                                       // one unwind code (the slot after it pads to an even count)
            p[4] = 4;                                       // the allocation is in effect after those 4 bytes
            p[5] = static_cast<uint8_t>((((size - 8) / 8) << 4) | 2);  // UWOP_ALLOC_SMALL
            size_t len = 8;
            if (flags) {
                put32(p + 8, handler_off);
                len = 12;
                for (uint64_t v : data) {
                    std::memcpy(p + len, &v, 8);
                    len += 8;
                }
            }
            cur += (len + 7) & ~size_t{7};
            return static_cast<uint32_t>(p - blob_);
        };
        const uint64_t tbl = reinterpret_cast<uint64_t>(tbl_);
        const uint32_t catch_info = info(1, 0x38, kGuestOff_st_seh_handler,
                                         {base + kGuestOff_st_seh_catch_land, unwind_ex_, tbl});  // UNW_FLAG_EHANDLER
        const uint32_t mid_info = info(2, 0x38, kGuestOff_st_seh_finally, {tbl});                    // UNW_FLAG_UHANDLER
        const uint32_t fault_info = info(1, 0x38, kGuestOff_st_seh_handler, {base + kGuestOff_st_seh_fault_land, unwind_ex_, tbl});
        const uint32_t veh_info = info(0, 0x28, 0, {});
        const uint32_t handler_info = info(0, 0x38, 0, {});
        // The frames of __C_specific_handler: a count, then {begin, end, filter (1: always) or __finally, landing address (0: a __finally)}.
        static constexpr uint8_t kJump[6] = {0xff, 0x25, 0, 0, 0, 0};  // jmp [rip]
        std::memcpy(blob_ + kSehJumpOff, kJump, sizeof kJump);
        std::memcpy(blob_ + kSehJumpOff + sizeof kJump, &c_handler_, 8);
        const auto two = [](uint32_t low, uint32_t high) { return low | uint64_t{high} << 32; };
        const uint32_t try_info = info(1, 0x38, kSehJumpOff, {two(1, kGuestOff_st_seh_try_begin), two(kGuestOff_st_seh_try_end, kGuestOff_st_seh_filter),
                                                              kGuestOff_st_seh_try_land});
        const uint32_t both_info = info(3, 0x38, kSehJumpOff, {two(2, kGuestOff_st_seh_try_finally_begin), two(kGuestOff_st_seh_try_finally_end, kGuestOff_st_seh_leave),
                                                               two(0, kGuestOff_st_seh_try_finally_begin), two(kGuestOff_st_seh_try_finally_end, kGuestOff_st_seh_leave), 0});
        auto* table = reinterpret_cast<gta6rt_runtime_function*>(blob_ + kSehTableOff);
        // Sorted by address. st_seh_finally and st_seh_veh are leaves (no unwind data, like compiler-generated leaf functions).
        table[0] = {kGuestOff_st_seh_handler, kGuestOff_st_seh_finally, handler_info};
        table[1] = {kGuestOff_st_seh_try, kGuestOff_st_seh_try_finally, try_info};
        table[2] = {kGuestOff_st_seh_try_finally, kGuestOff_st_seh_veh, both_info};
        table[3] = {kGuestOff_st_seh_catch, kGuestOff_st_seh_mid, catch_info};
        table[4] = {kGuestOff_st_seh_mid, kGuestOff_st_seh_fault, mid_info};
        table[5] = {kGuestOff_st_seh_fault, kGuestOff_st_seh_veh_call, fault_info};
        table[6] = {kGuestOff_st_seh_veh_call, kGuestOff_st_seh_loop, veh_info};
        if (gta6rt_status st = gta6rt_seh_add_function_table(base, table, 7, kBlobRegion); st != GTA6RT_OK) {
            *why = strf("gta6rt_seh_add_function_table: %s", gta6rt_status_name(st));
            return false;
        }
        seh_table_ = table;
        return true;
    }
    void teardown_seh() {
        if (seh_table_) gta6rt_seh_remove_function_table(seh_table_);
        seh_table_ = nullptr;
    }

    // The cases. Each starts from a zeroed table: +0 RaiseException thunk, +16 termination handler runs, +24 last exception code,
    // +32 ExceptionInformation[1], +40 handler runs, +48 the answer of st_seh_filter (see selftest_guest.S).
    void run_seh_cases(Report& rep) {
        using detail::Ctx;
        auto finish = [&](const char* name, const Ctx& c) {
            CaseResult cr;
            cr.name = name;
            cr.status = c.failed ? Status::Fail : Status::Pass;
            cr.detail = c.detail;
            rep.cases.push_back(std::move(cr));
        };
        const uint64_t tbl = reinterpret_cast<uint64_t>(tbl_);
        auto reset = [&] {
            std::memset(tbl_, 0, 64);
            tbl_[0] = raise_;
        };
        {
            Ctx c(*this);
            reset();
            GuestRet a;
            if (c.call(kGuestOff_st_seh_catch, {tbl, 0}, &a)) {
                c.expect("landing pad result", a.rax, 0x55, true);
                c.expect("exception code", tbl_[3], 0xE0000001, true);
                c.expect("handler runs", tbl_[5], 1);
            }
            finish("seh: __except catches RaiseException", c);
        }
        {
            Ctx c(*this);
            reset();
            GuestRet a;
            if (c.call(kGuestOff_st_seh_catch, {tbl, 1}, &a)) {
                c.expect("landing pad result", a.rax, 0x55, true);
                c.expect("exception code", tbl_[3], 0xE0000002, true);
                c.expect("handler runs", tbl_[5], 1);
                c.expect("__finally runs while unwinding", tbl_[2], 1);
            }
            finish("seh: __finally of the callee runs on the way", c);
        }
        {
            Ctx c(*this);
            reset();
            void* cookie = nullptr;
            const gta6rt_status st = gta6rt_seh_add_vectored_handler(1, reinterpret_cast<gta6rt_gva>(blob_) + kGuestOff_st_seh_veh, &cookie);
            c.expect("vectored handler registered", st == GTA6RT_OK, true);
            GuestRet a;
            if (st == GTA6RT_OK && c.call(kGuestOff_st_seh_veh_call, {tbl}, &a))
                c.expect("rax set by the handler, execution continued", a.rax, 0x100, true);
            if (cookie) gta6rt_seh_remove_vectored_handler(cookie);
            finish("seh: vectored handler continues execution", c);
        }
        {
            Ctx c(*this);
            reset();
            GuestRet a;
            if (c.call(kGuestOff_st_seh_fault, {tbl}, &a)) {
                c.expect("landing pad result", a.rax, 0x55, true);
                c.expect("exception code", tbl_[3], 0xC0000005, true);
                c.expect("fault address", tbl_[4], 0x10, true);
                c.expect("handler runs", tbl_[5], 1);
            }
            finish("seh: access violation (hardware fault) is handled", c);
        }
        // The same through the engine's own __C_specific_handler: mode 0 raises, mode 1 has two __finally in between, mode 2 writes to 0x10.
        static constexpr struct {
            const char* name;
            uint64_t code, finals;
        } kTries[] = {{"seh: __try and __except of a compiler", 0xE0000001, 0}, {"seh: __finally of a compiler, one in the other", 0xE0000002, 2}, {"seh: a fault in the __try of a compiler", 0xC0000005, 0}};
        for (uint64_t mode = 0; mode < 3; ++mode) {
            Ctx c(*this);
            reset();
            tbl_[6] = 1;  // EXCEPTION_EXECUTE_HANDLER
            GuestRet a;
            if (c.call(kGuestOff_st_seh_try, {tbl, mode}, &a)) {
                c.expect("the exception's code in the __except block", a.rax, kTries[mode].code, true);
                c.expect("exception code in the filter", tbl_[3], kTries[mode].code, true);
                c.expect("filter runs", tbl_[5], 1);
                c.expect("__finally runs", tbl_[2], kTries[mode].finals);
            }
            finish(kTries[mode].name, c);
        }
        // The title calls what is none of its code. At 0 twice: the second one finds what the first one left in the translator's tables.
        alignas(16) static uint8_t no_code[16] = {0xB8, 1, 0, 0, 0, 0xC3};  // mov eax, 1; ret, as data of ours
        const struct {
            const char* name;
            uint64_t target;
        } kJumps[] = {{"seh: a call through a null pointer", 0}, {"seh: a second call through a null pointer", 0}, {"seh: a call into data", reinterpret_cast<uint64_t>(no_code)}};
        for (const auto& j : kJumps) {
            Ctx c(*this);
            reset();
            tbl_[6] = 1;  // EXCEPTION_EXECUTE_HANDLER
            tbl_[7] = j.target;
            GuestRet a;
            if (c.call(kGuestOff_st_seh_try, {tbl, 3}, &a)) {
                c.expect("the exception's code in the __except block", a.rax, 0xC0000005, true);
                c.expect("exception code in the filter", tbl_[3], 0xC0000005, true);
                c.expect("fault address", tbl_[4], j.target, true);
                c.expect("filter runs", tbl_[5], 1);
            }
            finish(j.name, c);
        }
        {
            Ctx c(*this);
            reset();
            tbl_[7] = reinterpret_cast<uint64_t>(&gta6rt_selftest_four);
            GuestRet a;
            if (c.call(kGuestOff_st_seh_try, {tbl, 3}, &a)) {
                c.expect("nothing was raised", a.rax, 1);
                c.expect("the function's result", tbl_[7], 357);
            }
            finish("host call: the title calls a function of ours without an entry", c);
        }
        {
            Ctx c(*this);
            reset();
            tbl_[6] = 0xffffffff;  // EXCEPTION_CONTINUE_EXECUTION: RaiseException returns, and nothing is unwound
            GuestRet a;
            if (c.call(kGuestOff_st_seh_try, {tbl, 1}, &a)) {
                c.expect("the function goes on to its end", a.rax, 1);
                c.expect("filter runs", tbl_[5], 1);
                c.expect("__finally runs", tbl_[2], 0);
            }
            finish("seh: a filter that continues the execution", c);
        }
        {
            Ctx c(*this);
            reset();
            const uint64_t n = 2000;
            GuestRet a;
            const double t0 = now_ms();
            const bool ok = c.call(kGuestOff_st_seh_loop, {tbl, n}, &a);
            const double ms = now_ms() - t0;
            if (ok) {
                c.expect("sum of the landing pad results", a.rax, n * 0x55);
                c.expect("handler runs", tbl_[5], n);
                c.expect("__finally runs", tbl_[2], n / 2);
                rep.timings.push_back({"2000 exceptions in one guest call", ms, strf("%.1f us per raise, unwind and resume", ms * 1000.0 / n)});
            }
            finish("seh: 2000 exceptions in a row, no stack or call-level drift", c);
        }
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
    gta6rt_gva raise_ = 0, unwind_ex_ = 0, c_handler_ = 0;
    uint64_t* tbl_ = nullptr;
    gta6rt_runtime_function* seh_table_ = nullptr;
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

    out += "Leonida engine self-test\n";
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
            out += "hint: iOS grants this only to a process that is being debugged; start the app through a JIT-enabling tool, and on a "
                   "phone with TXM prepare the JIT first (Setup page, JIT)\n";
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

    Report rep = run_cases(runner);
    runner.run_host_call_cases(rep);
    mk.stage("seh setup");
    std::string seh_why;
    if (runner.setup_seh(&seh_why)) {
        runner.run_seh_cases(rep);
        runner.teardown_seh();
    } else {
        CaseResult cr;
        cr.name = "seh: setup";
        cr.status = Status::Fail;
        cr.detail = seh_why;
        rep.cases.push_back(std::move(cr));
    }
    out += format_report(rep);
    gta6rt_ios_jit_status after;
    gta6rt_ios_jit_status_get(&after);
    if (after.state == GTA6RT_JIT_STATE_READY)
        out += strf("JIT arena after the cases: %llu KiB used (peak %llu KiB) of %llu MiB, %llu live allocations, %llu refused\n",
                    static_cast<unsigned long long>(after.used_bytes >> 10), static_cast<unsigned long long>(after.peak_bytes >> 10),
                    static_cast<unsigned long long>(after.arena_bytes >> 20), static_cast<unsigned long long>(after.live_allocations),
                    static_cast<unsigned long long>(after.refused_allocations));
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
