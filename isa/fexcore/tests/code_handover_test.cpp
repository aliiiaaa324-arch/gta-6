// code_handover.h with the real FEXCore, on arm64 Linux (natively or under qemu-user). The code memory is a small split arena of a few
// buffers (jit_arena.h over a memfd). Threads sleep in host calls at one and two call levels and one spins in guest code, while others
// compile until the arena has been filled several times; every result is checked, before and after.
//
//   code_handover_test [buffer KiB] [buffers] [compiling threads] [sleeping threads] [buffers to use up]
//
// CODE_CACHE=<folder>: with FEXCore's disk cache there (../code_cache.h), as "Keep translated code" has it. Some functions are run first, one
// after the other, and it is printed how many of them came from the cache and how many were translated; on a second run over the same folder
// they all come from it. (The cache also shares one translation between functions that differ only in their numbers, so the first run has
// hits too.)
#include <FEXCore/Config/Config.h>
#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/HostFeatures.h>
#include <FEXCore/Core/SignalDelegator.h>
#include <FEXCore/Core/Thunks.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/HLE/SyscallHandler.h>
#include <FEXCore/IR/IR.h>
#include <FEXCore/Utils/AllocatorHooks.h>
#include <FEXCore/Utils/LogManager.h>
#include <FEXCore/Utils/SHMStats.h>
#include <FEXCore/Utils/SplitJIT.h>

#include "../code_cache.h"
#include "../code_handover.h"
#include "../jit_arena.h"
#include "turnover_guest.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <mutex>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>
#include <vector>

using X = FEXCore::X86State::X86Reg;
using namespace gta6rt::fex;
using namespace gta6rt::fex::jit;

namespace {

int g_checks, g_failed;
#define CHECK(c, ...)                                 \
    do {                                              \
        ++g_checks;                                   \
        if (!(c)) {                                   \
            ++g_failed;                               \
            printf("FAIL %s:%d ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                      \
            printf("\n");                             \
        }                                             \
    } while (0)

constexpr size_t kCallRet = FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE;
constexpr size_t kGuestStack = 256 << 10;
constexpr size_t kGuestCode = 512u << 20;

struct Guest {
    FEXCore::Core::InternalThreadState* thread = nullptr;
    FEXCore::Core::CpuStateFrame* frame = nullptr;
    uint8_t* stack = nullptr;
    CodeSeat seat;
};

fextl::unique_ptr<FEXCore::Context::Context> g_ctx;
FEXCore::SignalDelegatorConfig g_cfg;
FEXCore::Core::CPUState::gdt_segment g_gdt[32]{};
uint64_t g_callback_return;
CodeHandover g_handover;
Arena g_arena;
thread_local Guest* t_guest;
std::atomic<uint64_t> g_rerouted{0};  // host calls that came back through the dispatcher

void* map(size_t n) {
    void* p = ::mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) abort();
    return p;
}

// ---- guest code ------------------------------------------------------------------------------------------------------------

std::mutex g_emit_mutex;
uint8_t* g_code;
size_t g_code_used;

template <typename Write>
uint64_t emit(size_t room, Write&& write) {
    std::lock_guard<std::mutex> l(g_emit_mutex);
    if (g_code_used + room > kGuestCode) abort();
    uint8_t* at = g_code + g_code_used;
    g_code_used += (write(at) + 63) & ~size_t(63);
    return reinterpret_cast<uint64_t>(at);
}

uint64_t emit_fn(uint32_t seed, uint32_t steps, uint64_t callee) {
    return emit(turnover::fn_bytes(steps), [&](uint8_t* at) { return turnover::write_fn(at, seed, steps, callee); });
}

// ---- a small embedder, the way fexcore_backend.cpp is one ----------------------------------------------------------------------

using HostFn = uint64_t (*)(uint64_t a, uint64_t b);
constexpr uint8_t kThunkId[32] = {'c', 'o', 'd', 'e', '-', 'h', 'a', 'n', 'd', 'o', 'v', 'e', 'r'};

extern "C" [[noreturn]] void resume(FEXCore::Core::CpuStateFrame* frame, uint64_t pc, uint64_t sp);
__asm__(".text\n.p2align 4\nresume:\n mov sp, x2\n mov x28, x0\n mov x16, x1\n mov x29, #0\n mov x1, #0\n br x16\n");

void thunk_entry(void* fn) {
    Guest* g = t_guest;
    auto& s = g->frame->State;
    const uint64_t buffer = g_handover.to_host(g->seat);
    s.gregs[X::REG_RAX] = reinterpret_cast<HostFn>(fn)(s.gregs[X::REG_RCX], s.gregs[X::REG_RDX]);
    if (g_handover.to_guest(g->seat, buffer)) return;
    g_rerouted.fetch_add(1, std::memory_order_relaxed);
    s.rip = *reinterpret_cast<uint64_t*>(s.gregs[X::REG_RSP]);
    s.gregs[X::REG_RSP] += 8;
    s.callret_sp = reinterpret_cast<uint64_t>(g->thread->CallRetStackBase) + kCallRet / 4;
    resume(g->frame, g_cfg.AbsoluteLoopTopAddressFillSRA, g->frame->ReturningStackLocation);
}

uint64_t emit_thunk(HostFn fn) {
    return emit(64, [&](uint8_t* at) {
        turnover::Writer w(at);
        w.bytes({0x48, 0xBF}).u64(reinterpret_cast<uint64_t>(fn)).bytes({0x0F, 0x3F});  // mov rdi,fn; FEX's thunk instruction
        for (uint8_t b : kThunkId) w.bytes({b});
        return w.size();
    });
}

class Delegator final : public FEXCore::SignalDelegator {
public:
    uintptr_t GetThunkCallbackRET() const override { return g_callback_return; }
} g_delegator;

class Syscalls final : public FEXCore::HLE::SyscallHandler {
public:
    void PreCompile() override { g_handover.before_compile(t_guest->seat); }
    void HandleSyscall(FEXCore::Core::CpuStateFrame*) override { abort(); }
    FEXCore::HLE::ExecutableRangeInfo QueryGuestExecutableRange(FEXCore::Core::InternalThreadState*, uint64_t) override { return {0, ~0ull, true}; }
    std::optional<FEXCore::ExecutableFileSectionInfo> LookupExecutableFileSection(FEXCore::Core::InternalThreadState*, uint64_t) override {
        return std::nullopt;
    }
} g_syscalls;

class Thunks final : public FEXCore::ThunkHandler {
public:
    FEXCore::ThunkedFunction* LookupThunk(const FEXCore::IR::SHA256Sum&) override { return &thunk_entry; }
} g_thunks;

struct Attached {
    Guest g;
    Attached() {
        g.stack = static_cast<uint8_t*>(map(kGuestStack));
        g.thread = g_ctx->CreateThread();
        g.frame = g.thread->CurrentFrame;
        auto& s = g.frame->State;
        s.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_GDT] = g_gdt;
        s.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_LDT] = g_gdt;
        s.cs_idx = FEXCore::Core::CPUState::DEFAULT_USER_CS << 3;
        s.cs_cached = FEXCore::Core::CPUState::CalculateGDTBase(g_gdt[FEXCore::Core::CPUState::DEFAULT_USER_CS]);
        s.mxcsr = 0x1F80;
        s.FCW = 0x27F;
        s.gregs[X::REG_RSP] = reinterpret_cast<uint64_t>(g.stack) + kGuestStack - 0x40;
        g.thread->CallRetStackBase = map(kCallRet);
        s.callret_sp = reinterpret_cast<uint64_t>(g.thread->CallRetStackBase) + kCallRet / 4;
        g.frame->Pointers.ThunkCallbackRet = g_callback_return;
        t_guest = &g;
        g_handover.attach(g.seat, g.thread);
    }
    ~Attached() {
        g_handover.detach(g.seat);
        void* callret = g.thread->CallRetStackBase;
        g_ctx->DestroyThread(g.thread);
        ::munmap(callret, kCallRet);
        ::munmap(g.stack, kGuestStack);
        t_guest = nullptr;
    }
};

uint64_t call(uint64_t fn, uint64_t a, uint64_t b) {
    Guest* g = t_guest;
    auto& s = g->frame->State;
    const uint64_t rsp = s.gregs[X::REG_RSP], rip = s.rip, level = g->frame->ReturningStackLocation;
    s.gregs[X::REG_RCX] = a;
    s.gregs[X::REG_RDX] = b;
    s.gregs[X::REG_RSP] = ((rsp - 0x100) & ~uint64_t(15)) + 8;
    g_handover.to_guest(g->seat);
    g_ctx->HandleCallback(g->thread, fn);
    g_handover.to_host(g->seat);
    const uint64_t r = s.gregs[X::REG_RAX];
    s.gregs[X::REG_RSP] = rsp;
    s.rip = rip;
    g->frame->ReturningStackLocation = level;
    return r;
}

// ---- code memory -------------------------------------------------------------------------------------------------------------

void* arena_mmap(void* addr, size_t n, int prot, int flags, int fd, off_t off) {
    if (!(prot & PROT_EXEC)) return ::mmap(addr, n, prot, flags, fd, off);
    g_handover.wait_for_room([&] { return g_arena.stats().largest_free >= n; }, 20000);
    if (void* p = g_arena.allocate(n)) return p;
    const auto st = g_arena.stats();
    printf("the arena has no room for %zu KiB: %zu of %zu KiB in use, %zu pieces\n", n >> 10, st.used >> 10, st.size >> 10, st.live);
    errno = ENOMEM;
    return MAP_FAILED;
}

int arena_munmap(void* addr, size_t n) {
    if (!g_arena.contains(addr)) return ::munmap(addr, n);
    return g_arena.release(addr, n) ? 0 : -1;
}

void start_engine(size_t buffer, unsigned buffers) {
    const size_t bytes = arena_bytes_for(buffer, buffers);
    const int fd = memfd_create("code", 0);
    if (fd < 0 || ftruncate(fd, static_cast<off_t>(bytes)) != 0) abort();
    void* run = ::mmap(nullptr, bytes, PROT_READ | PROT_EXEC, MAP_SHARED, fd, 0);
    void* write = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (run == MAP_FAILED || write == MAP_FAILED) abort();
    g_arena.assign(static_cast<uint8_t*>(run), static_cast<uint8_t*>(write), bytes);
    FEXCore::Allocator::SplitJIT = {reinterpret_cast<uintptr_t>(run), bytes, g_arena.write_delta(), buffer};
    FEXCore::Allocator::mmap = &arena_mmap;
    FEXCore::Allocator::munmap = &arena_munmap;

    LogMan::Throw::InstallHandler([](const char* m) { printf("[fex] FATAL %s\n", m), abort(); });
    LogMan::Msg::InstallHandler([](LogMan::DebugLevels l, const char* m) { if (l <= LogMan::INFO) printf("[fex] %s\n", m); });
    FEXCore::Config::Initialize();
    FEXCore::Config::Load();
    FEXCore::Config::ReloadMetaLayer();
    FEXCore::Config::Set(FEXCore::Config::CONFIG_IS64BIT_MODE, "1");
    if (const std::string folder = code_cache_folder(getenv("CODE_CACHE"), getenv("HOME")); !folder.empty()) use_code_cache(folder);
    // With the disk cache, at the same place in every run if it is free (a hint only), so that what one run translated the next one finds.
    g_code = static_cast<uint8_t*>(::mmap(getenv("CODE_CACHE") ? reinterpret_cast<void*>(0x5000000000ull) : nullptr, kGuestCode,
                                          PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    if (g_code == MAP_FAILED) abort();
    g_callback_return = emit(16, [](uint8_t* at) { return turnover::Writer(at).bytes({0x0F, 0x3E, 0xCC, 0xCC}).size(); });

    FEXCore::HostFeatures h{};  // what every Armv8.2 machine has
    h.DCacheLineLog2 = 4;
    h.SupportsCacheMaintenanceOps = h.SupportsCRC = h.SupportsAtomics = h.SupportsRCPC = true;
    h.ProcessFeatures.HostType = FEXCore::HostFeatures::HostTypeEnum::Linux;
    h.ProcessFeatures.Is64BitMode = 1;
    h.CPUMIDRs.assign(4, 0x610F0000u);
    h.ProcessPID = static_cast<uint32_t>(getpid());
    g_ctx = FEXCore::Context::Context::CreateNewContext(h);
    g_ctx->SetSignalDelegator(&g_delegator);
    g_ctx->SetSyscallHandler(&g_syscalls);
    g_ctx->SetThunkHandler(&g_thunks);
    if (!g_ctx->InitCore()) abort();
    g_handover.start(*g_ctx);
    g_cfg = g_delegator.GetConfig();
    auto& cs = g_gdt[FEXCore::Core::CPUState::DEFAULT_USER_CS];
    FEXCore::Core::CPUState::SetGDTBase(&cs, 0);
    FEXCore::Core::CPUState::SetGDTLimit(&cs, 0xF'FFFFu);
    cs.L = 1;
}

// ---- the test ------------------------------------------------------------------------------------------------------------------

std::mutex g_wake_mutex;
std::condition_variable g_wake_cv;
bool g_wake;
std::atomic<int> g_asleep{0};
uint64_t g_sleeping_fn;

uint64_t host_xor(uint64_t a, uint64_t b) { return a ^ b; }

uint64_t host_sleep(uint64_t a, uint64_t b) {
    std::unique_lock<std::mutex> l(g_wake_mutex);
    g_asleep.fetch_add(1);
    g_wake_cv.wait(l, [] { return g_wake; });
    return a + b;
}

uint64_t host_nested(uint64_t a, uint64_t b) { return call(g_sleeping_fn, a, b) + 5; }  // sleeps one call level further in

// Address space in use, from the list of mappings.
size_t address_space() {
    size_t total = 0;
    FILE* f = fopen("/proc/self/maps", "r");
    char line[512];
    unsigned long long from, to;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "%llx-%llx", &from, &to) == 2) total += static_cast<size_t>(to - from);
    if (f) fclose(f);
    return total;
}

int arg(int argc, char** argv, int i, int otherwise) { return argc > i ? atoi(argv[i]) : otherwise; }

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    mallopt(M_ARENA_MAX, 1);  // otherwise glibc reserves 64 MiB for each thread, which would hide what the engine reserves
    const size_t buffer = static_cast<size_t>(arg(argc, argv, 1, 1024)) << 10;
    const unsigned buffers = static_cast<unsigned>(arg(argc, argv, 2, 3));
    const int compilers = arg(argc, argv, 3, 4), sleepers = arg(argc, argv, 4, 12);
    const uint64_t goal = static_cast<uint64_t>(arg(argc, argv, 5, 20));
    const bool spin = buffers > 2;  // a thread that never leaves its buffer costs one for as long as it runs
    start_engine(buffer, buffers);
    printf("code memory of %zu KiB = %u buffers of %zu KiB; %d threads compile, %d sleep in a host call, %d spins in guest code\n",
           g_arena.stats().size >> 10, buffers, buffer >> 10, compilers, sleepers, spin);

    Attached main_thread;
    const uint64_t quick = emit_thunk(host_xor), sleep = emit_thunk(host_sleep), nested = emit_thunk(host_nested);
    if (getenv("CODE_CACHE")) {
        static FEXCore::SHMStats::ThreadStats counted{};
        t_guest->thread->ThreadStats = &counted;
        std::vector<uint64_t> fns;
        for (uint32_t i = 0; i < 40; ++i) fns.push_back(emit_fn(500 + i, 60, quick));
        unsigned wrong_cached = 0;
        for (uint32_t i = 0; i < 40; ++i)
            if (call(fns[i], 3, 9) != turnover::value(500 + i, 60, 3, 9) + (3 ^ 9)) ++wrong_cached;
        t_guest->thread->ThreadStats = nullptr;
        CHECK(wrong_cached == 0, "%u wrong results with the cache", wrong_cached);
        printf("code cache: %llu blocks came from it, %llu were translated\n",
               static_cast<unsigned long long>(counted.AccumulatedDiskCacheHitCount),
               static_cast<unsigned long long>(counted.AccumulatedDiskCacheMissCount));
        usleep(2000000);  // the writer's thread takes the new ones to the folder; the test ends without the engine being torn down
    }
    g_sleeping_fn = emit_fn(7, 3, sleep);
    const uint64_t nested_fn = emit_fn(9, 2, nested);
    const uint64_t spin_fn = emit(64, turnover::write_spin);
    CHECK(call(emit_fn(1, 4, quick), 11, 22) == turnover::value(1, 4, 11, 22) + (11 ^ 22), "a function with a host call");

    const size_t space_before = address_space();
    std::atomic<int> wrong{0};
    std::atomic<uint32_t> flag{0};
    std::atomic<bool> spinning{false};
    std::vector<std::thread> waiting;
    for (int i = 0; i < sleepers; ++i)
        waiting.emplace_back([&, i] {
            Attached me;
            const uint64_t a = 100 + static_cast<uint64_t>(i), b = 3;
            const uint64_t one = turnover::value(7, 3, a, b) + a + b, two = turnover::value(9, 2, a, b) + one + 5;
            for (int round = 0; round < 2; ++round)  // the second one after everybody was woken: the thread goes on as before
                if (call((i ^ round) & 1 ? nested_fn : g_sleeping_fn, a, b) != ((i ^ round) & 1 ? two : one)) wrong.fetch_add(1);
        });
    if (spin)
        waiting.emplace_back([&] {
            Attached me;
            spinning = true;
            if (call(spin_fn, reinterpret_cast<uint64_t>(&flag), 41) != 42) wrong.fetch_add(1);
        });
    while (g_asleep.load() < sleepers || spinning.load() != spin) usleep(1000);
    const size_t each = (address_space() - space_before) / static_cast<size_t>(sleepers + spin);
    printf("address space per guest thread, with its stacks: %zu MiB\n", each >> 20);
    CHECK(each < (64u << 20), "%zu MiB of address space for each guest thread", each >> 20);

    constexpr uint32_t kSteps = 150;
    const auto t0 = std::chrono::steady_clock::now();
    std::atomic<uint64_t> functions{0};
    std::vector<std::thread> compiling;
    for (int c = 0; c < compilers; ++c)
        compiling.emplace_back([&, c] {
            Attached me;
            for (uint32_t n = 0; g_ctx->GetLatestCodeBufferGeneration() < goal; ++n) {
                const uint32_t seed = static_cast<uint32_t>(c) * 1000003u + n;
                const uint64_t f = emit_fn(seed, kSteps, quick), b = seed ^ 0x5555;
                for (uint64_t a = seed; a < seed + 2ull; ++a)
                    if (call(f, a, b) != turnover::value(seed, kSteps, a, b) + (a ^ b)) wrong.fetch_add(1);
                functions.fetch_add(1);
            }
        });
    for (auto& t : compiling) t.join();
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    {
        std::lock_guard<std::mutex> l(g_wake_mutex);
        g_wake = true;
    }
    g_wake_cv.notify_all();
    flag = 1;
    for (auto& t : waiting) t.join();

    const auto st = g_arena.stats();
    printf("%llu functions compiled in %.1f s; %llu buffers used one after the other; %llu host calls came back through the dispatcher; "
           "%zu KiB in use, %zu at most\n",
           static_cast<unsigned long long>(functions.load()), seconds,
           static_cast<unsigned long long>(g_ctx->GetLatestCodeBufferGeneration().load()), static_cast<unsigned long long>(g_rerouted.load()),
           st.used >> 10, st.peak >> 10);
    CHECK(wrong.load() == 0, "%d wrong results", wrong.load());
    CHECK(st.refused == 0, "%zu requests for code memory refused", st.refused);
    CHECK(g_rerouted.load() >= static_cast<uint64_t>(sleepers), "the sleeping threads were moved to a newer buffer");
    CHECK(call(emit_fn(3, 4, quick), 1, 2) == turnover::value(3, 4, 1, 2) + 3, "the main thread still runs guest code");
    CHECK(g_arena.stats().live == 2, "%zu pieces of code memory at the end: the dispatcher and one buffer expected", g_arena.stats().live);
    printf("code_handover_test: %d checks, %d failed\n", g_checks, g_failed);
    fflush(stdout);
    _exit(g_failed ? 1 : 0);
}
