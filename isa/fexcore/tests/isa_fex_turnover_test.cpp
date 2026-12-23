// The arm64 backend while FEXCore's code memory is used up several times over (code_handover.h). Threads are asleep in the places a title's
// threads sleep in: a thunk handler, one call level further in, a handler of a guest exception, a handler that resumes the guest elsewhere.
// One spins in guest code. The others compile until enough code buffers have been used one after the other.
//
// Built twice for iOS: with ordinary code memory, and (TURNOVER_SPLIT) with the split arena of a phone with TXM in its Simulator form.

#include <gta6rt/isa.h>
#include <gta6rt/nt_layout.h>

#include "../../tests/test_common.h"
#include "fexcore_internal.h"
#include "turnover_guest.h"

#include <FEXCore/Utils/AllocatorHooks.h>

#include <atomic>
#include <ctime>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/mman.h>

#if TURNOVER_SPLIT
#include <gta6rt/ios_jit.h>
#endif

namespace {

constexpr size_t kGuestCode = 256u << 20;
constexpr uint32_t kSteps = 400;
#if TURNOVER_SPLIT
constexpr uint32_t kArenaMiB = 72;
constexpr uint64_t kBuffers = 6;  // the arena holds three
#else
constexpr uint64_t kBuffers = 4;  // 16, 32, 64 and 128 MiB
#endif

uint64_t now_ms() {
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000;
}

uint64_t buffers_used() {
    return gta6rt::fex::context()->GetLatestCodeBufferGeneration().load();
}

// ---- code memory in use --------------------------------------------------------------------------------------------------------

#if TURNOVER_SPLIT
void watch_code_memory() {
    const int rc = gta6rt_ios_jit_acquire(GTA6RT_JIT_MODE_SPLIT_STANDIN, kArenaMiB, 0);
    gta6rt_ios_jit_status st;
    gta6rt_ios_jit_status_get(&st);
    CHECK(rc == GTA6RT_JIT_OK, "split arena: %d (%s)", rc, st.message);
}

long pieces_of_code_memory() {
    gta6rt_ios_jit_status st;
    gta6rt_ios_jit_status_get(&st);
    CHECK(st.refused_allocations == 0, "%llu requests refused", static_cast<unsigned long long>(st.refused_allocations));
    return static_cast<long>(st.live_allocations);
}
#else
std::atomic<long> g_pieces{0};
std::mutex g_pieces_mutex;
std::vector<void*> g_piece_list;

void* counting_mmap(void* addr, size_t n, int prot, int flags, int fd, off_t off) {
    void* p = ::mmap(addr, n, prot, flags, fd, off);
    if ((prot & PROT_EXEC) && p != MAP_FAILED) {
        std::lock_guard<std::mutex> l(g_pieces_mutex);
        g_piece_list.push_back(p);
        ++g_pieces;
    }
    return p;
}

int counting_munmap(void* addr, size_t n) {
    {
        std::lock_guard<std::mutex> l(g_pieces_mutex);
        for (void*& p : g_piece_list)
            if (p == addr) p = nullptr, --g_pieces;
    }
    return ::munmap(addr, n);
}

void watch_code_memory() {
    FEXCore::Allocator::mmap = &counting_mmap;
    FEXCore::Allocator::munmap = &counting_munmap;
}

long pieces_of_code_memory() {
    return g_pieces.load();
}
#endif

// ---- guest code ----------------------------------------------------------------------------------------------------------------

std::mutex g_emit_mutex;
uint8_t* g_code = nullptr;
size_t g_code_used = 0;

template <typename Write>
gta6rt_gva emit(size_t room, Write&& write) {
    std::lock_guard<std::mutex> l(g_emit_mutex);
    if (g_code_used + room > kGuestCode) {
        std::printf("FAIL isa_fex_turnover_test: out of guest code memory after %llu code buffers\n", static_cast<unsigned long long>(buffers_used()));
        _exit(3);
    }
    uint8_t* at = g_code + g_code_used;
    g_code_used += (write(at) + 63) & ~size_t(63);
    return reinterpret_cast<gta6rt_gva>(at);
}

gta6rt_gva emit_fn(uint32_t seed, uint32_t steps, gta6rt_gva callee) {
    return emit(turnover::fn_bytes(steps), [&](uint8_t* at) { return turnover::write_fn(at, seed, steps, callee); });
}

gta6rt_gva thunk(gta6rt_frame_handler h, const char* name) {
    gta6rt_thunk_desc d{};
    d.kind = GTA6RT_THUNK_FRAME;
    d.fn = reinterpret_cast<const void*>(h);
    d.debug_name = name;
    gta6rt_gva t = 0;
    CHECK(gta6rt_isa_make_thunk(&d, &t) == GTA6RT_OK, "make %s", name);
    return t;
}

uint64_t call(gta6rt_gva f, uint64_t a, uint64_t b) {
    return gta6rt_isa_call_guest4(f, a, b, 0, 0);
}

// ---- host functions that sleep -------------------------------------------------------------------------------------------------

std::mutex g_wake_mutex;
std::condition_variable g_wake_cv;
bool g_wake = false;
std::atomic<int> g_asleep{0};
gta6rt_gva g_sleep_fn = 0, g_elsewhere = 0;

void sleep_until_woken() {
    std::unique_lock<std::mutex> l(g_wake_mutex);
    g_asleep.fetch_add(1);
    g_wake_cv.wait(l, [] { return g_wake; });
}

void h_xor(gta6rt_guest_frame* f, void*) {
    f->rax = f->rcx ^ f->rdx;
}

void h_sleep(gta6rt_guest_frame* f, void*) {
    sleep_until_woken();
    f->rax = f->rcx + f->rdx;
}

void h_nested(gta6rt_guest_frame* f, void*) {
    f->rax = call(g_sleep_fn, f->rcx, f->rdx) + 5;
}

void h_resume_elsewhere(gta6rt_guest_frame*, void*) {
    gta6rt_x64_context c;
    CHECK(gta6rt_isa_capture_guest_context(&c) == GTA6RT_OK, "capture");
    sleep_until_woken();
    c.rip = g_elsewhere;
    gta6rt_isa_resume_guest_context(&c);
}

gta6rt_fault_action on_fault(gta6rt_x64_exception_record* rec, gta6rt_x64_context* ctx, void*) {
    if (rec->code != 0xC0000005 || rec->params[1] != 16) return GTA6RT_FAULT_CONTINUE_SEARCH;
    sleep_until_woken();
    ctx->rax = 0x1234;
    ctx->rip += 3;  // the load
    return GTA6RT_FAULT_RESUME;
}

// ---- threads ----------------------------------------------------------------------------------------------------------------------

struct Shared {
    gta6rt_gva fn[4] = {};  // asleep in: a thunk, a thunk one level further in, an exception handler, a handler that resumes elsewhere
    gta6rt_gva quick = 0, spin = 0;
    std::atomic<uint32_t> flag{0};
    std::atomic<bool> spinning{false};
    std::atomic<int> wrong{0};
    std::atomic<uint64_t> functions{0};
};

struct Arg {
    Shared* s;
    int index;
};

uint64_t expected(int kind, uint64_t a, uint64_t b) {
    const uint64_t one = turnover::value(7, 3, a, b) + a + b;
    const uint64_t of[4] = {one, turnover::value(9, 2, a, b) + one + 5, 0x1234 + 1, 2};
    return of[kind];
}

template <void (*Body)(Shared&, int)>
void* guest_thread(void* p) {
    const auto* a = static_cast<Arg*>(p);
    gta6rt_teb_desc d{};
    void* teb = nullptr;
    if (gta6rt_isa_thread_attach(&d, &teb) != GTA6RT_OK) {
        a->s->wrong.fetch_add(1);
        return nullptr;
    }
    Body(*a->s, a->index);
    gta6rt_isa_thread_detach();
    return nullptr;
}

void sleeper(Shared& s, int i) {
    const uint64_t b = 3;
    for (int round = 0; round < 2; ++round) {  // the second one after everybody was woken: the thread goes on as before
        const int kind = (i + round) % 4;
        const uint64_t a = kind == 2 ? 16 : 100 + static_cast<uint64_t>(i);
        const uint64_t got = call(s.fn[kind], a, b);
        if (got == expected(kind, a, b)) continue;
        s.wrong.fetch_add(1);
        std::printf("sleeper %d, kind %d, round %d: 0x%llx, not 0x%llx\n", i, kind, round, static_cast<unsigned long long>(got),
                    static_cast<unsigned long long>(expected(kind, a, b)));
    }
}

void spinner(Shared& s, int) {
    s.spinning = true;
    if (call(s.spin, reinterpret_cast<uint64_t>(&s.flag), 41) != 42) s.wrong.fetch_add(1);
}

void compiler(Shared& s, int index) {
    for (uint32_t n = 0; buffers_used() < kBuffers; ++n) {
        const uint32_t seed = static_cast<uint32_t>(index) * 1000003u + n;
        const gta6rt_gva f = emit_fn(seed, kSteps, s.quick);
        const uint64_t b = seed ^ 0x5555;
        for (uint64_t a = seed; a < seed + 2ull; ++a)
            if (call(f, a, b) != turnover::value(seed, kSteps, a, b) + (a ^ b)) s.wrong.fetch_add(1);
        s.functions.fetch_add(1);
    }
}

pthread_t start(void* (*body)(void*), Arg* a) {
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 8u << 20);
    pthread_t t;
    CHECK(pthread_create(&t, &at, body, a) == 0, "pthread_create");
    pthread_attr_destroy(&at);
    return t;
}

void* watchdog(void*) {
    sleep(100);
    std::printf("FAIL isa_fex_turnover_test: not finished after 100 s, %llu code buffers used, %ld pieces of code memory held\n",
                static_cast<unsigned long long>(buffers_used()), pieces_of_code_memory());
    _exit(3);
}

size_t address_space() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t n = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &n) != KERN_SUCCESS) return 0;
    return static_cast<size_t>(info.virtual_size);
}

// What FEXCore drops has to read as zero: it drops tables of code addresses this way, and Darwin's MADV_DONTNEED keeps the bytes.
void test_dropped_pages() {
    constexpr size_t kSize = 1u << 20;
    auto* p = static_cast<uint8_t*>(FEXCore::Allocator::VirtualAlloc(kSize));
    memset(p, 0xAB, kSize);
    FEXCore::Allocator::VirtualDontNeed(p + 16384, kSize / 2);
    bool dropped = true, kept = true;
    for (size_t i = 0; i < kSize; ++i) (i >= 16384 && i < 16384 + kSize / 2 ? dropped : kept) &= p[i] == (i >= 16384 && i < 16384 + kSize / 2 ? 0 : 0xAB);
    CHECK(dropped, "pages that were dropped read as zero");
    CHECK(kept, "the pages around them keep their contents");
    p[16384] = 1;
    CHECK(p[16384] == 1 && p[16385] == 0, "a dropped page can be written again");
    memset(p, 0xAB, kSize);
    FEXCore::Allocator::VirtualDontNeed(p + 100, 1000);  // not whole pages
    CHECK(p[99] == 0xAB && p[100] == 0 && p[1099] == 0 && p[1100] == 0xAB, "a range that is not whole pages is cleared in place");
    FEXCore::Allocator::VirtualFree(p, kSize);
}

void test_turnover() {
    constexpr int kSleepers = 16, kCompilers = 4;
    Shared s;
    s.quick = thunk(h_xor, "test!xor");
    g_sleep_fn = s.fn[0] = emit_fn(7, 3, thunk(h_sleep, "test!sleep"));
    s.fn[1] = emit_fn(9, 2, thunk(h_nested, "test!nested"));
    s.fn[2] = emit(64, [](uint8_t* at) {  // mov rax,[rcx]; inc rax; ret
        return turnover::Writer(at).bytes({0x48, 0x8B, 0x01, 0x48, 0xFF, 0xC0, 0xC3}).size();
    });
    const gta6rt_gva resume = thunk(h_resume_elsewhere, "test!resume");
    s.fn[3] = emit(64, [&](uint8_t* at) {
        turnover::Writer w(at);
        w.bytes({0x48, 0x83, 0xEC, 0x28, 0x48, 0xB8}).u64(resume).bytes({0xFF, 0xD0});  // sub rsp,28h; mov rax,resume; call rax
        w.bytes({0xB8, 1, 0, 0, 0, 0x48, 0x83, 0xC4, 0x28, 0xC3});                      // mov eax,1; add rsp,28h; ret
        g_elsewhere = reinterpret_cast<gta6rt_gva>(at) + w.size();
        w.bytes({0xB8, 2, 0, 0, 0, 0x48, 0x83, 0xC4, 0x28, 0xC3});                      // mov eax,2; add rsp,28h; ret
        return w.size();
    });
    s.spin = emit(64, turnover::write_spin);

    Arg args[kSleepers + 1 + kCompilers];
    pthread_t waiting[kSleepers + 1], compiling[kCompilers];
    const size_t space = address_space();
    for (int i = 0; i < kSleepers; ++i) waiting[i] = start(guest_thread<sleeper>, &(args[i] = {&s, i}));
    waiting[kSleepers] = start(guest_thread<spinner>, &(args[kSleepers] = {&s, 0}));
    while (g_asleep.load() < kSleepers || !s.spinning.load()) usleep(1000);
    const size_t each = (address_space() - space) / (kSleepers + 1);
    std::printf("address space per guest thread, with its 8 MiB stack: %.1f MiB\n", double(each) / (1u << 20));
    CHECK(each < (64u << 20), "%zu MiB of address space for each guest thread", each >> 20);

    const uint64_t t0 = now_ms();
    for (int i = 0; i < kCompilers; ++i) compiling[i] = start(guest_thread<compiler>, &(args[kSleepers + 1 + i] = {&s, i}));
    for (pthread_t t : compiling) pthread_join(t, nullptr);
    std::printf("%llu functions compiled in %llu ms; %llu code buffers used one after the other; %ld pieces of code memory held\n",
                static_cast<unsigned long long>(s.functions.load()), static_cast<unsigned long long>(now_ms() - t0),
                static_cast<unsigned long long>(buffers_used()), pieces_of_code_memory());
    CHECK(pieces_of_code_memory() <= 4, "the dispatcher, the newest buffer, the one before it and the one that is spun in: %ld", pieces_of_code_memory());
    {
        std::lock_guard<std::mutex> l(g_wake_mutex);
        g_wake = true;
    }
    g_wake_cv.notify_all();
    s.flag = 1;
    for (pthread_t t : waiting) pthread_join(t, nullptr);
    CHECK(s.wrong.load() == 0, "%d wrong results", s.wrong.load());
    CHECK(call(emit_fn(3, 4, s.quick), 1, 2) == turnover::value(3, 4, 1, 2) + 3, "the main thread still runs guest code");
    CHECK(pieces_of_code_memory() == 2, "the dispatcher and one buffer are left: %ld", pieces_of_code_memory());
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    pthread_t w;
    pthread_create(&w, nullptr, watchdog, nullptr);
    test_dropped_pages();
    watch_code_memory();
    gta6rt_isa_config cfg{GTA6RT_TEB_SHARE, 0};
    CHECK(gta6rt_isa_init(&cfg) == GTA6RT_OK, "init");
    static uint64_t peb[256];
    gta6rt_isa_set_peb(peb);
    CHECK(gta6rt_isa_set_guest_fault_handler(&on_fault, nullptr) == GTA6RT_OK, "fault handler");
    void* m = mmap(nullptr, kGuestCode, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    CHECK(m != MAP_FAILED, "guest code memory");
    g_code = static_cast<uint8_t*>(m);
    gta6rt_isa_register_guest_code(reinterpret_cast<gta6rt_gva>(m), kGuestCode);
    gta6rt_teb_desc d{};
    void* teb = nullptr;
    CHECK(gta6rt_isa_thread_attach(&d, &teb) == GTA6RT_OK, "main attach");
    test_turnover();
    std::printf("isa_fex_turnover_test: %d checks, %d failed\n", g_checks, g_fails);
    std::fflush(stdout);
    _exit(g_fails ? 1 : 0);
}
