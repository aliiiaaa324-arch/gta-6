#pragma once

// The cases of the engine self-test, independent of how guest code is executed.
//
// A Runner calls Win64 x86-64 functions of the blob in ios_selftest_guest.inc. Two Runners exist:
//   - ios_selftest.cpp    : through FEXCore inside the iPhone app (the point of the whole exercise);
//   - tools/selftest_native_test.cpp : natively on a Linux x86-64 machine (CI job "guest-native").
// Every expected value below is therefore checked twice: on real x86-64 hardware, where it can only be right if the blob and
// the expectation agree, and under FEXCore, where a difference means the translation (or the JIT memory) is broken.
//
// Plain C++17, no platform headers: it compiles with g++ on Linux and clang on iOS.

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "ios_selftest_guest.inc"

namespace gta6rt::selftest {

struct GuestRet {
    uint64_t rax = 0;
    uint64_t xmm0 = 0;  // low 64 bits of xmm0 (a double result)
};

class Runner {
public:
    virtual ~Runner() = default;
    // Win64 call of the blob function at byte offset `off`. Bit i of float_mask: args[i] is a double passed in xmm i.
    // On failure returns false and says why in *err.
    virtual bool call(uint32_t off, const uint64_t* args, uint32_t n, uint32_t float_mask, GuestRet* out, std::string* err) = 0;
    // Addresses the guest may call: a host function x -> 3x + 1, and one that ignores its argument, calls the blob's st_add3(1, 2, 3)
    // from the host side (a re-entry into guest code from inside a guest call) and returns that.
    virtual uint64_t host_triple_plus_one() = 0;
    virtual uint64_t host_reenter() = 0;
    // 4 KiB of ordinary data memory (not code), 16-byte aligned, for the guest to read and write.
    virtual uint8_t* scratch() = 0;
    // Whether the guest may run AVX2 instructions (a guest executing one that FEX does not offer would end the process).
    virtual bool avx2() = 0;
    // Monotonic milliseconds.
    virtual double now_ms() = 0;
};

enum class Status { Pass, Fail, Skip };

struct CaseResult {
    std::string name;
    Status status = Status::Fail;
    std::string detail;
};

struct Timing {
    std::string name;
    double ms = 0;
    std::string detail;
};

struct Report {
    std::vector<CaseResult> cases;
    std::vector<Timing> timings;
    int count(Status s) const {
        int n = 0;
        for (const CaseResult& c : cases) n += c.status == s;
        return n;
    }
    // True when something ran and nothing failed.
    bool ok() const { return count(Status::Fail) == 0 && count(Status::Pass) > 0; }
};

#if defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
inline std::string strf(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) return std::string();
    if (static_cast<size_t>(n) < sizeof buf) return std::string(buf, static_cast<size_t>(n));
    std::string out(static_cast<size_t>(n) + 1, '\0');
    va_start(ap, fmt);
    std::vsnprintf(&out[0], out.size(), fmt, ap);
    va_end(ap);
    out.resize(static_cast<size_t>(n));
    return out;
}

namespace detail {

inline uint64_t dbits(double d) {
    uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u;
}
inline double bitsd(uint64_t u) {
    double d;
    std::memcpy(&d, &u, sizeof d);
    return d;
}
inline unsigned long long ull(uint64_t v) { return static_cast<unsigned long long>(v); }

// One case in progress: calls into the Runner and builds the detail text.
struct Ctx {
    Runner& r;
    std::string detail;
    std::string err;
    bool failed = false;

    explicit Ctx(Runner& runner) : r(runner) {}

    bool call(uint32_t off, std::initializer_list<uint64_t> a, GuestRet* out, uint32_t float_mask = 0) {
        uint64_t v[16] = {};
        uint32_t n = 0;
        for (uint64_t x : a) v[n++] = x;
        err.clear();
        if (r.call(off, v, n, float_mask, out, &err)) return true;
        note(strf("call failed: %s", err.empty() ? "no reason given" : err.c_str()));
        failed = true;
        return false;
    }
    void note(const std::string& s) {
        if (!detail.empty()) detail += "; ";
        detail += s;
    }
    // Records `what = got`, and a mismatch with what it should have been.
    void expect(const char* what, uint64_t got, uint64_t want, bool hex = false) {
        if (got == want) {
            note(hex ? strf("%s=%#llx", what, ull(got)) : strf("%s=%llu", what, ull(got)));
        } else {
            note(hex ? strf("%s=%#llx, wanted %#llx", what, ull(got), ull(want))
                     : strf("%s=%llu, wanted %llu", what, ull(got), ull(want)));
            failed = true;
        }
    }
    void expect_true(const char* what, bool ok) {
        note(strf("%s %s", what, ok ? "ok" : "WRONG"));
        if (!ok) failed = true;
    }
};

inline void zero(Runner& r) { std::memset(r.scratch(), 0, 4096); }

// ---- the cases ------------------------------------------------------------------------------------------------

inline void case_loop(Ctx& c) {
    GuestRet a, b, d;
    if (!c.call(kGuestOff_st_sum_to_n, {1000}, &a)) return;
    c.expect("sum(1000)", a.rax, 500500);
    if (!c.call(kGuestOff_st_sum_to_n, {0}, &b)) return;
    c.expect("sum(0)", b.rax, 0);
    if (!c.call(kGuestOff_st_sum_to_n, {1}, &d)) return;
    c.expect("sum(1)", d.rax, 1);
}

inline void case_double(Ctx& c) {
    GuestRet a, b;
    if (!c.call(kGuestOff_st_fmuladd, {dbits(3.0), dbits(4.0), dbits(4.0)}, &a, 0x7)) return;
    c.expect_true("sqrt(3*4+4)=4", bitsd(a.xmm0) == 4.0);
    if (!c.call(kGuestOff_st_fmuladd, {dbits(1.5), dbits(2.0), dbits(1.0)}, &b, 0x7)) return;
    c.expect_true("sqrt(1.5*2+1)=2", bitsd(b.xmm0) == 2.0);
}

inline void case_bits(Ctx& c) {
    GuestRet a, b, d, e;
    if (!c.call(kGuestOff_st_bits, {0xF0F0}, &a)) return;
    c.expect("bits(0xf0f0)", a.rax, 0xF08, true);
    if (!c.call(kGuestOff_st_bits, {1}, &b)) return;
    c.expect("bits(1)", b.rax, 0x1, true);
    if (!c.call(kGuestOff_st_bits, {1ull << 63}, &d)) return;
    c.expect("bits(1<<63)", d.rax, 0x3F01, true);
    if (!c.call(kGuestOff_st_bits, {0x00FF00FF00FF00FFull}, &e)) return;
    c.expect("bits(00ff00ff00ff00ff)", e.rax, 0x3720, true);
}

inline void case_copy(Ctx& c) {
    zero(c.r);
    uint8_t* m = c.r.scratch();
    for (int i = 0; i < 64; ++i) m[i] = static_cast<uint8_t>(i * 7 + 1);
    GuestRet a;
    if (!c.call(kGuestOff_st_copy, {reinterpret_cast<uint64_t>(m + 256), reinterpret_cast<uint64_t>(m), 37}, &a)) return;
    c.expect("rep movsb returned", a.rax, 37);
    c.expect_true("37 bytes copied", std::memcmp(m + 256, m, 37) == 0);
    c.expect_true("38th byte untouched", m[256 + 37] == 0);
}

inline void case_atomics(Ctx& c) {
    zero(c.r);
    auto* p = reinterpret_cast<uint64_t*>(c.r.scratch() + 512);
    *p = 5;
    GuestRet a, b, d;
    if (!c.call(kGuestOff_st_cmpxchg, {reinterpret_cast<uint64_t>(p), 5, 9}, &a)) return;
    c.expect("cmpxchg(5->9) saw", a.rax, 5);
    c.expect("memory", *p, 9);
    if (!c.call(kGuestOff_st_cmpxchg, {reinterpret_cast<uint64_t>(p), 5, 11}, &b)) return;
    c.expect("cmpxchg(5->11) saw", b.rax, 9);
    c.expect("memory kept", *p, 9);
    *p = 100;
    if (!c.call(kGuestOff_st_xadd, {reinterpret_cast<uint64_t>(p), 23}, &d)) return;
    c.expect("xadd(+23) saw", d.rax, 100);
    c.expect("memory", *p, 123);
}

inline void case_guest_calls_host(Ctx& c) {
    GuestRet a, b;
    if (!c.call(kGuestOff_st_call_host, {c.r.host_triple_plus_one(), 14}, &a)) return;
    c.expect("host(14)", a.rax, 43);
    if (!c.call(kGuestOff_st_call_host, {c.r.host_triple_plus_one(), 0}, &b)) return;
    c.expect("host(0)", b.rax, 1);
}

inline void case_host_reenters_guest(Ctx& c) {
    GuestRet a;
    if (!c.call(kGuestOff_st_call_host, {c.r.host_reenter(), 0}, &a)) return;
    c.expect("guest->host->guest add3(1,2,3)", a.rax, 17);
}

inline void case_sse(Ctx& c) {
    zero(c.r);
    uint8_t* m = c.r.scratch() + 768;
    const float a[4] = {1, 2, 3, 4}, b[4] = {5, 6, 7, 8};
    std::memcpy(m + 20, a, sizeof a);  // 4 bytes off a 16-byte boundary: the guest loads with movups
    std::memcpy(m + 40, b, sizeof b);  // 8 bytes off
    GuestRet r;
    if (!c.call(kGuestOff_st_vec, {reinterpret_cast<uint64_t>(m), reinterpret_cast<uint64_t>(m + 20), reinterpret_cast<uint64_t>(m + 40)}, &r))
        return;
    const float want[4] = {6, 14, 24, 36};
    c.expect_true("a*b+a = 6,14,24,36", std::memcmp(m, want, sizeof want) == 0);
}

inline void case_recursion(Ctx& c) {
    GuestRet a;
    if (!c.call(kGuestOff_st_fib, {20}, &a)) return;
    c.expect("fib(20)", a.rax, 6765);
}

inline bool case_avx2(Ctx& c) {
    if (!c.r.avx2()) return false;
    zero(c.r);
    auto* m = reinterpret_cast<int32_t*>(c.r.scratch() + 1024);
    for (int i = 0; i < 8; ++i) {
        m[8 + i] = i + 1;   // a = 1..8
        m[16 + i] = i + 2;  // b = 2..9
    }
    GuestRet r;
    if (!c.call(kGuestOff_st_avx2, {reinterpret_cast<uint64_t>(m), reinterpret_cast<uint64_t>(m + 8), reinterpret_cast<uint64_t>(m + 16)},
                &r))
        return true;
    const int32_t want[8] = {3, 8, 15, 24, 35, 48, 63, 80};
    c.expect_true("256-bit a*b+a", std::memcmp(m, want, sizeof want) == 0);
    return true;
}

}  // namespace detail

// Runs every case, then the timing probes (which are also correctness checks of their results).
inline Report run_cases(Runner& r) {
    using namespace detail;
    Report rep;
    auto finish = [&](const char* name, Ctx& c) {
        CaseResult cr;
        cr.name = name;
        cr.status = c.failed ? Status::Fail : Status::Pass;
        cr.detail = c.detail;
        rep.cases.push_back(std::move(cr));
    };
    auto run = [&](const char* name, void (*fn)(Ctx&)) {
        Ctx c(r);
        fn(c);
        finish(name, c);
    };

    // The very first guest call of the process includes FEX's first translation; the second is the same code warm.
    {
        Ctx c(r);
        GuestRet a, b, d;
        const double t0 = r.now_ms();
        const bool ok1 = c.call(kGuestOff_st_add3, {1, 2, 3}, &a);
        const double t1 = r.now_ms();
        const bool ok2 = ok1 && c.call(kGuestOff_st_add3, {1, 2, 3}, &b);
        const double t2 = r.now_ms();
        if (ok1) c.expect("add3(1,2,3)", a.rax, 17);
        if (ok2) c.expect("again", b.rax, 17);
        if (ok2 && c.call(kGuestOff_st_add3, {~0ull, 0, 1}, &d)) c.expect("add3(-1,0,1)", d.rax, 3);
        rep.timings.push_back({"first guest call", t1 - t0, "includes the first translation of the code"});
        rep.timings.push_back({"second guest call", t2 - t1, "same code, translated already"});
        finish("add3 (lea)", c);
    }
    run("counted loop (add/dec/jnz)", case_loop);
    run("sse2 double (mulsd/addsd/sqrtsd)", case_double);
    run("popcnt, bsr", case_bits);
    run("rep movsb", case_copy);
    run("lock cmpxchg, lock xadd", case_atomics);
    run("guest calls a host function", case_guest_calls_host);
    run("host function re-enters the guest", case_host_reenters_guest);
    run("sse single (movups/mulps/addps)", case_sse);
    run("recursion (call/ret, guest stack)", case_recursion);
    {
        Ctx c(r);
        if (case_avx2(c)) {
            finish("avx2 (vpmulld/vpaddd, ymm)", c);
        } else {
            CaseResult cr;
            cr.name = "avx2 (vpmulld/vpaddd, ymm)";
            cr.status = Status::Skip;
            cr.detail = "the host does not offer AVX2 to the guest";
            rep.cases.push_back(std::move(cr));
        }
    }

    // Timing probes. n(n+1)/2 and fib are exact, so a wrong result is a failed case, not just a slow number.
    {
        Ctx c(r);
        const uint64_t n = 30000000ull;
        GuestRet a;
        const double t0 = r.now_ms();
        const bool ok = c.call(kGuestOff_st_sum_to_n, {n}, &a);
        const double ms = r.now_ms() - t0;
        if (ok) {
            c.expect("sum(30,000,000)", a.rax, n * (n + 1) / 2);
            const double mips = ms > 0 ? 3.0 * static_cast<double>(n) / (ms * 1000.0) : 0;
            rep.timings.push_back({"loop, 90 M guest instructions", ms, strf("%.0f M instructions per second", mips)});
        }
        finish("loop result", c);
    }
    {
        Ctx c(r);
        GuestRet a;
        const double t0 = r.now_ms();
        const bool ok = c.call(kGuestOff_st_fib, {28}, &a);
        const double ms = r.now_ms() - t0;
        if (ok) {
            c.expect("fib(28)", a.rax, 317811);
            const double calls = 1028457.0;  // 2 * fib(29) - 1
            rep.timings.push_back({"recursion, 1,028,457 calls", ms, strf("%.1f M calls per second", ms > 0 ? calls / (ms * 1000.0) : 0)});
        }
        finish("recursion result", c);
    }
    return rep;
}

// The text the app shows and copies. ASCII only (it travels through C strings).
inline std::string format_report(const Report& rep) {
    std::string out;
    int i = 0;
    for (const CaseResult& c : rep.cases) {
        const char* tag = c.status == Status::Pass ? "ok  " : c.status == Status::Fail ? "FAIL" : "skip";
        out += strf("%2d %s %s\n", ++i, tag, c.name.c_str());
        if (!c.detail.empty()) out += strf("        %s\n", c.detail.c_str());
    }
    if (!rep.timings.empty()) {
        out += "timings\n";
        for (const Timing& t : rep.timings)
            out += strf("  %-30s %9.3f ms  %s\n", t.name.c_str(), t.ms, t.detail.c_str());
    }
    out += strf("result: %d passed, %d failed, %d skipped\n", rep.count(Status::Pass), rep.count(Status::Fail),
                rep.count(Status::Skip));
    return out;
}

}  // namespace gta6rt::selftest
