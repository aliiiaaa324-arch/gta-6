// Runs the engine self-test's guest code natively, on a Linux x86-64 machine, through the same cases the iPhone app runs
// through FEXCore (host/src/selftest_core.h). If this passes, the expected values in the cases are what real x86-64 hardware
// computes for those bytes; on the phone, a case that fails is then the translation's (or the JIT memory's) fault, not the
// test's. Also runs the whole suite again from a copy of the blob at an odd address, which proves the code is position
// independent (it is copied to an arbitrary address on the device).
//
//   g++ -std=c++17 -O1 -Wall -Wextra -Werror -I host/src host/tools/selftest_native_test.cpp -o selftest_native && ./selftest_native
#if !defined(__x86_64__) || !defined(__linux__)
#error "this harness runs x86-64 code natively: Linux x86-64 only"
#endif

#include <sys/mman.h>
#include <time.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "selftest_core.h"

using namespace gta6rt::selftest;

#define MS_ABI __attribute__((ms_abi))

namespace {

class NativeRunner;
NativeRunner* g_runner = nullptr;

class NativeRunner final : public Runner {
public:
    explicit NativeRunner(size_t offset_in_map) {
        map_ = static_cast<uint8_t*>(
            mmap(nullptr, 1 << 16, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (map_ == MAP_FAILED) {
            std::perror("mmap");
            std::exit(2);
        }
        blob_ = map_ + offset_in_map;
        std::memcpy(blob_, kSelfTestGuest, sizeof kSelfTestGuest);
        scratch_ = static_cast<uint8_t*>(std::aligned_alloc(16, 4096));
        g_runner = this;
    }
    ~NativeRunner() override {
        g_runner = nullptr;
        std::free(scratch_);
        munmap(map_, 1 << 16);
    }

    bool call(uint32_t off, const uint64_t* args, uint32_t n, uint32_t float_mask, GuestRet* out, std::string* err) override {
        const uintptr_t fn = reinterpret_cast<uintptr_t>(blob_) + off;
        if (float_mask == 0 && n <= 4) {
            using F = uint64_t(MS_ABI*)(uint64_t, uint64_t, uint64_t, uint64_t);
            const uint64_t a[4] = {n > 0 ? args[0] : 0, n > 1 ? args[1] : 0, n > 2 ? args[2] : 0, n > 3 ? args[3] : 0};
            out->rax = reinterpret_cast<F>(fn)(a[0], a[1], a[2], a[3]);
            return true;
        }
        if (float_mask == 0x7 && n == 3) {
            using F = double(MS_ABI*)(double, double, double);
            double d[3];
            for (int i = 0; i < 3; ++i) std::memcpy(&d[i], &args[i], 8);
            const double r = reinterpret_cast<F>(fn)(d[0], d[1], d[2]);
            std::memcpy(&out->xmm0, &r, 8);
            return true;
        }
        *err = strf("the native runner has no call shape for %u args, float mask %#x", n, float_mask);
        return false;
    }
    uint64_t host_triple_plus_one() override { return reinterpret_cast<uint64_t>(&triple_plus_one); }
    uint64_t host_reenter() override { return reinterpret_cast<uint64_t>(&reenter); }
    uint8_t* scratch() override { return scratch_; }
    bool avx2() override { return __builtin_cpu_supports("avx2"); }
    double now_ms() override {
        timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
    }

    uint8_t* blob() const { return blob_; }

private:
    static uint64_t MS_ABI triple_plus_one(uint64_t x) { return x * 3 + 1; }
    static uint64_t MS_ABI reenter(uint64_t) {
        using F = uint64_t(MS_ABI*)(uint64_t, uint64_t, uint64_t);
        return reinterpret_cast<F>(g_runner->blob() + kGuestOff_st_add3)(1, 2, 3);
    }

    uint8_t* map_ = nullptr;
    uint8_t* blob_ = nullptr;
    uint8_t* scratch_ = nullptr;
};

bool run_once(const char* label, size_t offset) {
    NativeRunner r(offset);
    std::printf("== %s (blob at %p)\n", label, static_cast<const void*>(r.blob()));
    const Report rep = run_cases(r);
    std::fputs(format_report(rep).c_str(), stdout);
    return rep.ok();
}

}  // namespace

int main() {
    const bool a = run_once("page aligned", 0);
    const bool b = run_once("odd address", 0x123);
    std::printf("native x86-64 run: %s\n", a && b ? "PASS" : "FAIL");
    return a && b ? 0 : 1;
}
