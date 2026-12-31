// The faults, their places and the ways into the title's settings: Mandy/Leonida (crates/leonida-game/src/hooks.rs, GPL-3.0-or-later).
// The range allocator's repair is Victory-xmem's (vMohammad24, GPL-3.0-or-later), the held detail distance VIctory-Hydra's (ToLIManl), the
// lower budget for streamed memory larpcity's (larp) by way of BareMetalVI-iOS (crates/baremetal-hle/src/modules/stream_budget.rs, GPL-3.0).
#include "title_fixes.h"

#include "title_graphics.h"

#include <gta6rt/isa.h>
#include <gta6rt/os.h>
#ifdef __APPLE__
#include <mach/mach.h>

#include <gta6rt/mach_vm_compat.h>
#endif

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <vector>

namespace host::title {

namespace {

std::uint64_t g_base;

void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::fputs("[title] ", stderr);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

struct Code {
    std::vector<std::uint8_t> bytes;
    Code& operator()(std::initializer_list<std::uint8_t> b) {
        bytes.insert(bytes.end(), b);
        return *this;
    }
    Code& address(const void* p) {
        const auto v = reinterpret_cast<std::uint64_t>(p);
        const auto* b = reinterpret_cast<const std::uint8_t*>(&v);
        bytes.insert(bytes.end(), b, b + sizeof v);
        return *this;
    }
    Code& address(std::uint64_t v) { return address(reinterpret_cast<const void*>(v)); }
    gta6rt_gva place() const {
        gta6rt_gva at = 0;
        return gta6rt_isa_put_code(g_base, bytes.data(), bytes.size(), &at) == GTA6RT_OK ? at : 0;
    }
};

using Bytes = std::vector<std::uint8_t>;

bool holds(std::uint32_t rva, const Bytes& bytes) { return !std::memcmp(reinterpret_cast<const void*>(g_base + rva), bytes.data(), bytes.size()); }

bool replace(std::uint32_t rva, const Bytes& was, const Bytes& now) {
    return holds(rva, was) && gta6rt_isa_patch_code(g_base + rva, now.data(), now.size()) == GTA6RT_OK;
}

gta6rt_gva thunk(gta6rt_frame_handler handler, const char* name) {
    const gta6rt_thunk_desc d{GTA6RT_THUNK_FRAME, reinterpret_cast<const void*>(handler), nullptr, name};
    gta6rt_gva at = 0;
    return gta6rt_isa_make_thunk(&d, &at) == GTA6RT_OK ? at : 0;
}

// `rip`: where a RIP-relative operand lies among the bytes.
bool detour(std::uint32_t rva, const Bytes& entry, gta6rt_gva target, gta6rt_gva* original, const Bytes& rip = {}) {
    return target && gta6rt_isa_detour(g_base + rva, entry.data(), entry.size(), rip.data(), rip.size(), target, original) == GTA6RT_OK;
}

template <class T>
volatile T& in_image(std::uint32_t rva) { return *reinterpret_cast<volatile T*>(g_base + rva); }

// ---- faults ----

// The title's 16-bit range allocator reads a slot's two sizes before it takes its lock: two job workers can both find a slot too small and
// overwrite a live node, after which a list is a circle (a worker never comes back) or a link is -1. The function runs under the
// allocator's own lock, which counts re-entries.
gta6rt_gva g_slot_ensure;

bool lock_the_range_allocator() {
    constexpr std::uint32_t kSlotEnsure = 0xBC0380, kLockObject = 0x76B8E70, kLock = 0x4B40, kUnlock = 0x4D9DAB0;
    Code c;
    c({0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20});                                        // push rsi, rdi, rbx; sub rsp, 20h
    c({0x48, 0x89, 0xCE, 0x89, 0xD7, 0x4C, 0x89, 0xC3});                                  // mov rsi, rcx; mov edi, edx; mov rbx, r8
    c({0x48, 0xB9}).address(g_base + kLockObject)({0x48, 0xB8}).address(g_base + kLock)({0xFF, 0xD0});
    c({0x48, 0x89, 0xF1, 0x89, 0xFA, 0x49, 0x89, 0xD8});                                  // mov rcx, rsi; mov edx, edi; mov r8, rbx
    c({0x48, 0xB8}).address(&g_slot_ensure)({0xFF, 0x10});                                // the function as it was
    c({0x48, 0x89, 0xC3});                                                                // mov rbx, rax
    c({0x48, 0xB9}).address(g_base + kLockObject)({0x48, 0xB8}).address(g_base + kUnlock)({0xFF, 0xD0});
    c({0x48, 0x89, 0xD8, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0x5F, 0x5E, 0xC3});                // mov rax, rbx; add rsp, 20h; pop rbx, rdi, rsi; ret
    return detour(kSlotEnsure, {0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x41, 0x8B, 0x68, 0x04, 0x4C, 0x89, 0xC7}, c.place(), &g_slot_ensure);
}

// Its test for a free node takes the link -1 for one; the merge then writes 20 bytes times 0xFFFFFFFF past the array. The two list heads are
// the array's last nodes, so everything from the lower head up is no free node: je -> jbe.
bool refuse_the_broken_link() {
    return replace(0xAD52DB, {0x66, 0x39, 0x0D, 0x4E, 0x9D, 0x5B, 0x08, 0x74, 0x0A}, {0x66, 0x39, 0x0D, 0x4E, 0x9D, 0x5B, 0x08, 0x76, 0x0A});
}

// Without a sound output the mixer returns with its lock held and the title ends about 15 s later (exe+0x4dcbc9d). The early return goes to
// the same function's exit that gives the lock back.
bool unlock_the_sound_mixer() {
    return holds(0x5267C7F, {0x48, 0x89, 0xF9, 0x48, 0x81, 0xC4, 0x68, 0x04, 0x00, 0x00, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C,
                             0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC5, 0xF8, 0x77, 0xE9, 0x13, 0x5E, 0xB3, 0xFF}) &&
           replace(0x5267747, {0x0F, 0x84, 0xAE, 0x05, 0x00, 0x00}, {0x0F, 0x84, 0x32, 0x05, 0x00, 0x00});
}

// Job batches take a context (38.5 KB) from a pool made once; when the workers get too little CPU time it runs out and the title ends
// (exe+0x8f67e7). The pool is made four times as large.
constexpr std::uint32_t kPoolSizeOf = 0x50CEF40;

void on_pool_size(gta6rt_guest_frame* f, void*) {
    const auto own = static_cast<std::uint32_t>(gta6rt_isa_call_guest4(g_base + kPoolSizeOf, f->rcx, f->rdx, f->r8, f->r9));
    std::uint32_t made = own;
    if (static_cast<std::uint32_t>(f->r8) == 0x2B868553) {
        made = std::max(own, static_cast<std::uint32_t>(std::min<std::uint64_t>(std::uint64_t{own} * 4, 4096)));
        say("job pool: %u batch contexts instead of %u", made, own);
    }
    f->rax = made;
}

bool enlarge_the_job_pool() {
    constexpr std::uint8_t kCall[] = {0xE8, 0xDB, 0x4D, 0x5F, 0xFF};
    const gta6rt_gva target = thunk(&on_pool_size, "title!job pool size");
    return target && gta6rt_isa_retarget_call(g_base + 0x5ADA160, kCall, target) == GTA6RT_OK;
}

// Code that calls the handler with a function's first four arguments and goes on at *original as if it had been called itself.
gta6rt_gva before(gta6rt_gva handler, const gta6rt_gva* original) {
    if (!handler) return 0;
    Code c;
    c({0x48, 0x83, 0xEC, 0x48});  // sub rsp, 48h; the arguments to [rsp + 20h]…
    c({0x48, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x54, 0x24, 0x28, 0x4C, 0x89, 0x44, 0x24, 0x30, 0x4C, 0x89, 0x4C, 0x24, 0x38});
    c({0x48, 0xB8}).address(handler)({0xFF, 0xD0});
    c({0x48, 0x8B, 0x4C, 0x24, 0x20, 0x48, 0x8B, 0x54, 0x24, 0x28, 0x4C, 0x8B, 0x44, 0x24, 0x30, 0x4C, 0x8B, 0x4C, 0x24, 0x38});
    c({0x48, 0x83, 0xC4, 0x48, 0x48, 0xB8}).address(original)({0xFF, 0x20});  // add rsp, 48h; jmp [original]
    return c.place();
}

// ---- memory for streamed textures and models ----

// Bytes: what may be handed out, what is, the pool it comes from; whether something was refused since the last frame; ten kinds' budgets.
constexpr std::uint32_t kBudget = 0x9C3E060, kUsed = 0x98D26D8, kPoolSize = 0x71BFAC8, kRefused = 0x98D26D0, kKinds = 0x98D26E0;
constexpr std::uint64_t kMiB = 1 << 20, kPage = 0x10000;  // it counts in pages
std::uint64_t g_budget;  // asked for, 0: the title's

// Before the title makes the pool, whose size it has taken from the budget by now: a page that is never handed out is never written, so the
// lower budget is what counts, and the pool leaves room for more. With all of it in use the title refuses what it wants to load and lowers
// the detail of what matters least.
gta6rt_gva g_make_pool;

void on_make_pool(gta6rt_guest_frame*, void*) {
    const std::uint64_t own = in_image<std::uint64_t>(kBudget);
    if (!g_budget || own <= g_budget) return;
    for (int i = 0; i < 10; ++i) {
        volatile std::uint64_t& kind = in_image<std::uint64_t>(kKinds + i * 8);
        kind = static_cast<std::uint64_t>(static_cast<double>(kind) / static_cast<double>(own) * static_cast<double>(g_budget)) / kPage * kPage;
    }
    in_image<std::uint64_t>(kBudget) = g_budget;
    say("streamed textures and models: up to %llu MiB instead of %llu", static_cast<unsigned long long>(g_budget / kMiB), static_cast<unsigned long long>(own / kMiB));
}

bool lower_the_budget() {
    const char* asked = std::getenv("GTA6RT_TITLE_STREAM_MIB");
    g_budget = asked ? std::strtoull(asked, nullptr, 10) * kMiB : 0;
    return detour(0x1E6C110, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54}, before(thunk(&on_make_pool, "title!streaming pool"), &g_make_pool), &g_make_pool);
}

// A frame that waits for something that is refused stands for good, because the title makes room only between frames. So after 10 s of refusals
// without any change there is more to hand out, and less again once nothing was refused for a while. A budget below what is in use would read
// as room without end.
void adapt_the_budget(bool in_vain, bool refused, std::uint64_t used, std::uint64_t budget) {
    using Clock = std::chrono::steady_clock;
    static constexpr std::uint64_t kStep = 256 * kMiB, kSpare = 128 * kMiB;
    thread_local Clock::time_point moved = Clock::now(), given = Clock::now();
    const auto now = Clock::now();
    if (!in_vain) moved = now;
    if (refused) given = now;
    if (!g_budget || budget < g_budget) return;
    const std::uint64_t pool = in_image<std::uint64_t>(kPoolSize);
    std::uint64_t next = budget;
    if (now - moved > std::chrono::seconds(10)) next = std::min(budget + kStep, std::max(pool, budget));
    else if (now - given > std::chrono::seconds(30)) next = std::min(budget, std::max(g_budget, (used + kSpare) / kPage * kPage));
    if (next == budget) return;
    in_image<std::uint64_t>(kBudget) = next;
    moved = now;
    say("streamed textures and models: up to %llu MiB now", static_cast<unsigned long long>(next / kMiB));
}

// While that memory is used up, the thread that loads into it tries what was refused again and again without a pause. A turn of its loop
// waits 1 ms first when the one before was refused memory and changed nothing, but not when the loop is to quit or another thread waits for
// the turn to end. The loop's own wait, which has no limit, stands just before this place: no lock is held here.
gta6rt_gva g_stream_pass;

void on_stream_pass(gta6rt_guest_frame* f, void*) {
    constexpr std::uint32_t kLoader = 0x7BC5D90, kPool = 0xB0, kQuit = 0x10, kFlush = 0xBBE8;
    const auto byte = [](std::uint64_t at) { return *reinterpret_cast<const volatile std::uint8_t*>(at); };
    const std::uint64_t loader = in_image<std::uint64_t>(kLoader);
    if (!loader || f->rcx != loader + kPool) return;

    using Clock = std::chrono::steady_clock;
    thread_local std::uint64_t used, budget;
    thread_local Clock::time_point began;
    const std::uint64_t used_now = in_image<std::uint64_t>(kUsed), budget_now = in_image<std::uint64_t>(kBudget);
    const bool refused = in_image<std::uint8_t>(kRefused);
    const bool in_vain = refused && used_now == used && budget_now == budget && Clock::now() - began < std::chrono::milliseconds(20);
    adapt_the_budget(in_vain, refused, used_now, budget_now);
    if (in_vain && !byte(loader + kQuit) && !byte(loader + kFlush)) usleep(1000);
    used = used_now, budget = budget_now, began = Clock::now();
}

bool rest_the_loader() {
    return detour(0x2590E60, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54}, before(thunk(&on_stream_pass, "title!loader's turn"), &g_stream_pass), &g_stream_pass);
}

// ---- graphics settings ----

constexpr std::uint32_t kDetailDistance = 0xA15E200;  // f32, what the title draws with
constexpr std::uint32_t kCurrentBlock = 0x848, kPending = 0x2488, kRestartPending = 0x248B, kSetSlot = 0x40;  // of its settings manager

std::mutex g_mu;  // graphics, its file, the texts, the step
Graphics g_graphics;
Values* g_values;
std::string g_file, g_filed;
bool g_said = false;
std::atomic<bool> g_changed{false};
std::atomic<std::uint32_t> g_detail{0};  // the held distance's bits, 0: the title's
int g_step = 0;                          // how many steps lighter than chosen the scene is drawn (gta6rt_scene_step)
std::atomic<int> g_least_step{0};        // gta6rt_title_least_step
std::atomic<double> g_scale{-1};         // what the title was last told to draw at, -1: it has not asked yet
gta6rt_gva g_apply, g_asked, g_reset, g_drawn_size;

void hold_the_detail() {
    std::uint32_t word = 0;
    if (const auto d = g_graphics.detail_distance(g_step)) std::memcpy(&word, &*d, sizeof word);
    g_detail.store(word, std::memory_order_relaxed);
}

// The values into a block the title takes next; g_mu is held.
void put(std::uint8_t* block) {
    g_graphics.put(block);
    hold_the_detail();
    if (const std::string kept = g_graphics.kept(); kept != g_filed && !g_file.empty()) {
        const std::string next = g_file + ".new";
        std::ofstream(next, std::ios::binary | std::ios::trunc) << kept;
        if (std::rename(next.c_str(), g_file.c_str()) == 0) g_filed = kept;
    }
    if (!g_said) say("graphics settings: %s", g_graphics.summary().c_str());
    g_said = true;
}

// Before frame_settings_mgr_apply(manager, block, flag), the only writer of the settings the title runs with.
void on_apply(gta6rt_guest_frame* f, void*) {
    std::lock_guard lk(g_mu);
    put(reinterpret_cast<std::uint8_t*>(f->rdx));
}

// Another step than in the last frame: the numbers of the title's data with it, before the frame that begins.
void follow_the_step() {
    const int step = std::max(gta6rt_scene_step(), g_least_step.load(std::memory_order_relaxed));
    if (step == g_step) return;
    std::lock_guard lk(g_mu);
    g_step = step;
    hold_the_detail();
    if (g_values) g_values->hold(g_graphics.held(step));
    say("the scene is drawn %d of %d steps lighter than chosen", step, Graphics::kSteps);
}

// Before frame_settings_mgr_needs_update(manager), asked once a frame before the update can run: the place to hand over a change.
void on_asked(gta6rt_guest_frame* f, void*) {
    follow_the_step();
    static std::uint32_t own = 0, ours = 0;
    auto* at = reinterpret_cast<volatile std::uint32_t*>(g_base + kDetailDistance);
    const std::uint32_t held = g_detail.load(std::memory_order_relaxed), now = *at;
    if (now != ours) own = now;
    if (const std::uint32_t want = held ? held : own; want != now && (held || now == ours)) *at = want;
    ours = held;
    if (!g_changed.load(std::memory_order_acquire)) return;
    const std::uint64_t manager = f->rcx;
    const auto flag = [&](std::uint32_t at) { return *reinterpret_cast<const volatile std::uint8_t*>(manager + at) != 0; };
    if (flag(kPending) || flag(kRestartPending)) return;  // it has a change of its own under way: next frame
    alignas(16) std::uint8_t block[kSettingsBlock];
    std::memcpy(block, reinterpret_cast<const void*>(manager + kCurrentBlock), sizeof block);
    {
        std::lock_guard lk(g_mu);
        g_changed.store(false, std::memory_order_relaxed);
        g_said = false;
        put(block);
    }
    const std::uint64_t set = *reinterpret_cast<const std::uint64_t*>(*reinterpret_cast<const std::uint64_t*>(manager) + kSetSlot);
    gta6rt_isa_call_guest4(set, manager, reinterpret_cast<std::uint64_t>(block), 0, 0);
}

double chosen_scale() {
    std::lock_guard lk(g_mu);
    return g_graphics.drawn_scale();
}

// Before frame_reset_cb_output_render_size(): the title makes its render targets anew, the only time at which it may be told another size.
// Its own settings ask for that when one changes that needs it. We do not: asked for from the wrong thread, the reset frees what the next
// frame is being built with.
void on_reset(gta6rt_guest_frame*, void*) { g_scale.store(chosen_scale()); }

std::atomic<std::uint64_t> g_drawn{0};  // width << 32 | height

// frame_upscaler_fsr_render_size(fsr, *width, *height, output width, output height) -> height
void on_drawn_size(gta6rt_guest_frame* f, void*) {
    gta6rt_guest_args a{};
    a.count = 5;
    a.args[0] = f->rcx, a.args[1] = f->rdx, a.args[2] = f->r8, a.args[3] = f->r9;
    a.args[4] = *reinterpret_cast<const std::uint32_t*>(f->rsp + 0x28);
    gta6rt_guest_ret r{};
    gta6rt_isa_call_guest(g_drawn_size, &a, &r);
    f->rax = r.rax;
    if (double unasked = -1; g_scale.load() < 0) g_scale.compare_exchange_strong(unasked, chosen_scale());
    auto* const wide = reinterpret_cast<std::int32_t*>(f->rdx);
    auto* const high = reinterpret_cast<std::int32_t*>(f->r8);
    if (g_scale.load() > 0) {
        const auto [width, height] = drawn_size(g_scale.load(), static_cast<std::int32_t>(f->r9), static_cast<std::int32_t>(a.args[4]));
        *wide = width;
        *high = height;
        f->rax = static_cast<std::uint32_t>(height);
    }
    g_drawn.store(std::uint64_t{static_cast<std::uint32_t>(*wide)} << 32 | static_cast<std::uint32_t>(*high), std::memory_order_relaxed);
}

bool take_the_settings() {
    return detour(0x1D70C40, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53}, before(thunk(&on_apply, "title!settings"), &g_apply), &g_apply);
}

bool take_changes() {
    return detour(0x4F6C90, {0x8B, 0x91, 0x40, 0x08, 0x00, 0x00, 0xB0, 0x01}, before(thunk(&on_asked, "title!settings asked"), &g_asked), &g_asked);
}

bool take_the_drawn_size() {
    return detour(0x26192A0, {0x56, 0x48, 0x81, 0xEC, 0x10, 0x02, 0x00, 0x00}, before(thunk(&on_reset, "title!frame reset"), &g_reset), &g_reset) &&
           detour(0x28EF680, {0x41, 0x56, 0x56, 0x57, 0x53}, thunk(&on_drawn_size, "title!drawn size"), &g_drawn_size);
}

// ---- numbers of the title's data ----

gta6rt_gva g_reset_asked;

bool peek([[maybe_unused]] std::uint64_t from, [[maybe_unused]] void* to, [[maybe_unused]] std::size_t size) {
#ifdef __APPLE__
    mach_vm_size_t got = 0;
    return mach_vm_read_overwrite(mach_task_self(), from, size, reinterpret_cast<mach_vm_address_t>(to), &got) == KERN_SUCCESS && got == size;
#else
    return false;
#endif
}

// The method of the title's device that says whether the frame's resources are to be made anew, whole: the byte it returns.
void on_reset_asked(gta6rt_guest_frame* f, void*) {
    const std::uint64_t from = *reinterpret_cast<const std::uint64_t*>(f->rsp) - g_base;
    std::string said;
    f->rax = g_values->answer(from <= UINT32_MAX ? static_cast<std::uint32_t>(from) : 0, &said);
    if (!said.empty()) say("the world: %s", said.c_str());
}

bool take_the_world() {
    return detour(0x2473680, {0x8A, 0x05, 0x9A, 0xAD, 0x16, 0x05}, thunk(&on_reset_asked, "title!reset asked"), &g_reset_asked, {2});
}

int asked_number(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::atoi(v) : 0;
}

// ---- the sizes of what is shown ----
//
// As a Series S the title shows the world in a picture of 1920x1080 and over it the menus and the text in one of 3840x2160, whatever the
// screen. On an M4 Pro the last step for a world picture of that size took 10 ms a frame, and the targets of the other size take 307 MiB.
// Where both are set was found by BareMetalVI-iOS (GPL-3.0; crates/baremetal-loader/src/resolution.rs, crates/baremetal-hle/src/modules/
// ui_size.rs), which runs with 1280x720 and 1920x1080 on an iPhone 17 Pro Max.

// The title stops when more than 2 MiB of the memory for the two are left over: jbe -> jmp.
bool allow_smaller_pictures() {
    return replace(0x247AF25, {0x48, 0x3D, 0xFF, 0xFF, 0x1F, 0x00, 0x76, 0x01, 0xCC}, {0x48, 0x3D, 0xFF, 0xFF, 0x1F, 0x00, 0xEB, 0x01, 0xCC});
}

// The title takes the size of the world's picture from its settings (rsi) when they are applied. Ours goes into them first, and then the
// title's own way for a size that changed is taken.
bool set_the_world_size() {
    constexpr std::uint32_t kSite = 0x224352B, kSetScreen = 0x2478130, kScreenLines = 0xA9438D0, kLinesChanged = 0xD8C3A0;
    const Bytes was = {0x8B, 0x0D, 0x9B, 0x03, 0x70, 0x08, 0x8B, 0x86, 0x04, 0x02, 0x00, 0x00, 0x39, 0xC1, 0x75, 0x0D, 0x8B, 0x96, 0x08, 0x02, 0x00,
                       0x00, 0xE8, 0xEA, 0x4B, 0x23, 0x00, 0xEB, 0x20, 0x8B, 0xBE, 0x08, 0x02, 0x00, 0x00, 0x8B, 0x2D, 0x7C, 0x03, 0x70, 0x08, 0x89,
                       0xC1, 0x89, 0xFA, 0xE8, 0xD3, 0x4B, 0x23, 0x00, 0x39, 0xFD, 0x74, 0x07, 0xB1, 0x01, 0xE8, 0x38, 0x8E, 0xB4, 0xFE};
    const std::uint32_t lines = static_cast<std::uint32_t>(asked_number("GTA6RT_TITLE_LINES"));
    Bytes now;
    const auto put = [&](std::initializer_list<std::uint8_t> b) { now.insert(now.end(), b); };
    const auto word = [&](std::uint32_t v) { put({static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}); };
    const auto to = [&](std::uint32_t rva) { word(rva - (kSite + static_cast<std::uint32_t>(now.size()) + 4)); };
    put({0xB8}), word(lines * 16 / 9), put({0x89, 0x86, 0x04, 0x02, 0x00, 0x00});  // mov eax, width; mov [rsi + 204h], eax
    put({0xBF}), word(lines), put({0x89, 0xBE, 0x08, 0x02, 0x00, 0x00});           // mov edi, lines; mov [rsi + 208h], edi
    put({0x8B, 0x2D}), to(kScreenLines);                                           // mov ebp, [the lines so far]
    put({0x89, 0xC1, 0x89, 0xFA, 0xE8}), to(kSetScreen);                           // mov ecx, eax; mov edx, edi; call
    put({0x39, 0xFD, 0x74, 0x07, 0xB1, 0x01, 0xE8}), to(kLinesChanged);            // cmp ebp, edi; je over the call; mov cl, 1; call
    put({0xEB, static_cast<std::uint8_t>(was.size() - now.size() - 2)});           // jmp to the end
    now.resize(was.size(), 0xCC);
    return replace(kSite, was, now);
}

// The start of its graphics is given the size of the other one in a description of the device and copies that first; everything is made from
// the copy. What is drawn by that size, prompts and panels, comes out larger: at 1080 lines twice as large.
gta6rt_gva g_start_graphics;

void on_start_graphics(gta6rt_guest_frame* f, void*) {
    auto* const device = reinterpret_cast<std::uint8_t*>(f->rcx);
    constexpr std::size_t kSize = 0x134, kShown = 0x13C;
    const std::uint32_t lines = static_cast<std::uint32_t>(asked_number("GTA6RT_TITLE_MENU_LINES")), now[] = {lines * 16 / 9, lines};
    std::uint32_t own[2];
    std::memcpy(own, device + kSize, sizeof own);
    if (!device[kShown] || now[0] >= own[0] || now[1] >= own[1]) return;
    std::memcpy(device + kSize, now, sizeof now);
    say("menus and text: drawn at %ux%u instead of %ux%u", now[0], now[1], own[0], own[1]);
}

bool show_the_menus_smaller() {
    constexpr std::uint32_t kStart = 0x19F4DF0;
    const Bytes entry = {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x70};
    return holds(kStart + 10, {0xC5, 0xF8, 0x29, 0x74, 0x24, 0x60, 0x48, 0x89, 0xCA, 0x48, 0x8D, 0x0D, 0xAE, 0xE9, 0xF4, 0x08, 0x41, 0xB8, 0xE8, 0x01, 0x00, 0x00}) &&
           detour(kStart, entry, before(thunk(&on_start_graphics, "title!start of the graphics"), &g_start_graphics), &g_start_graphics);
}

// ---- the pace of the world and of the sound ----
//
// Found by BareMetalVI-iOS (GPL-3.0; crates/baremetal-hle/src/modules/title_clock.rs, tools/lift-win/step_patch.h), which answers the
// title's clock and changes its translated code. Here the title's own code is changed.

// `vmulss xmmR, xmmA, [rate]` in the function of `size` bytes at `rva`, the only one there: it gives no more than 1.
bool at_most_the_whole(std::uint32_t rva, std::uint32_t size, std::uint8_t sources, std::uint32_t rate) {
    std::uint32_t site = 0, found = 0;
    for (std::uint32_t at = rva; at + 8 <= rva + size; ++at) {
        const std::uint32_t to = rate - (at + 8);
        const auto b = [&](int i) { return static_cast<std::uint8_t>(to >> (8 * i)); };
        if (holds(at, {0xC5, sources, 0x59, 0x0D, b(0), b(1), b(2), b(3)})) site = at, ++found;
    }
    if (found != 1) return false;
    Code c;
    c({0xC5, sources, 0x59, 0x0D, 22, 0, 0, 0});  // vmulss xmm1, xmmA, [the rate's copy]
    c({0xC5, 0xF2, 0x5D, 0x0D, 18, 0, 0, 0});     // vminss xmm1, xmm1, [1]
    c({0xFF, 0x25, 0, 0, 0, 0}).address(g_base + site + 8);
    const float data[] = {in_image<float>(rate), 1.0f};
    const auto* d = reinterpret_cast<const std::uint8_t*>(data);
    c.bytes.insert(c.bytes.end(), d, d + sizeof data);
    const gta6rt_gva stub = c.place();
    if (!stub) return false;
    const auto to = static_cast<std::uint32_t>(stub - (g_base + site + 5));
    const std::uint8_t jump[] = {0xE9, static_cast<std::uint8_t>(to), static_cast<std::uint8_t>(to >> 8), static_cast<std::uint8_t>(to >> 16),
                                 static_cast<std::uint8_t>(to >> 24), 0x0F, 0x1F, 0x00};
    return gta6rt_isa_patch_code(g_base + site, jump, sizeof jump) == GTA6RT_OK;
}

// `vmulss xmm0, xmm9, xmm0; vbroadcastss xmm0, xmm0`, the only pair in the function.
bool aim_at_most_the_whole() {
    constexpr std::uint32_t kAim = 0x2C8FE70, kSize = 0x4BC;
    const Bytes pair = {0xC5, 0xB2, 0x59, 0xC0, 0xC4, 0xE2, 0x79, 0x18, 0xC0};
    std::uint32_t site = 0, found = 0;
    for (std::uint32_t at = kAim; at + pair.size() <= kAim + kSize; ++at)
        if (holds(at, pair)) site = at, ++found;
    if (found != 1) return false;
    Code c;
    c({0xC5, 0xB2, 0x59, 0xC0, 0xC5, 0xFA, 0x5D, 0x05, 19, 0, 0, 0, 0xC4, 0xE2, 0x79, 0x18, 0xC0});  // vminss xmm0, xmm0, [1] between them
    c({0xFF, 0x25, 0, 0, 0, 0}).address(g_base + site + static_cast<std::uint32_t>(pair.size()))({0x00, 0x00, 0x80, 0x3F});
    const gta6rt_gva stub = c.place();
    if (!stub) return false;
    const auto to = static_cast<std::uint32_t>(stub - (g_base + site + 5));
    const std::uint8_t jump[] = {0xE9, static_cast<std::uint8_t>(to), static_cast<std::uint8_t>(to >> 8), static_cast<std::uint8_t>(to >> 16),
                                 static_cast<std::uint8_t>(to >> 24), 0x0F, 0x1F, 0x40, 0x00};
    return gta6rt_isa_patch_code(g_base + site, jump, sizeof jump) == GTA6RT_OK;
}

// Once a frame the title steps its clocks by the time that passed, but by 1/15 s at most: under 15 frames a second its world goes in slow
// motion. 62 other places read that constant, so the rule gets one of its own. Three places go a rate times the step of the way to a
// goal: beyond the whole way they swing about it, so that without limits there the step stays at 100 ms.
bool keep_the_time() {
    constexpr std::uint32_t kRule = 0x2226040, kFifteenth = 0x6159EC0;
    const Bytes rule = {0x45, 0x84, 0xC9, 0x74, 0x51, 0xC5, 0xFA, 0x10, 0x1D, 0x73, 0x3E, 0xF3, 0x03};
    if (!holds(kRule, rule) || in_image<float>(kFifteenth) != 1.0f / 15) return false;
    int ms = asked_number("GTA6RT_TITLE_STEP_MS");
    // 18 times the step for a person's place, 10 for the turn along a line of points, 10 or 2 for the direction somebody keeps.
    const bool whole = at_most_the_whole(0x102FFA0, 0x327, 0xFA, 0x615D84C) && at_most_the_whole(0x4B4FC60, 0x13C, 0xF2, 0x6159BD0) && aim_at_most_the_whole();
    ms = std::min(ms, whole ? 250 : 100);
    const float longest = static_cast<float>(ms) / 1000;
    Code c;
    const auto* f = reinterpret_cast<const std::uint8_t*>(&longest);
    c.bytes.assign(f, f + sizeof longest);
    const gta6rt_gva at = c.place();
    if (!at) return false;
    const auto to = static_cast<std::uint32_t>(at - (g_base + kRule + rule.size()));
    Bytes now = rule;
    std::memcpy(now.data() + 9, &to, 4);
    if (!replace(kRule, rule, now)) return false;
    say("a frame moves the world by up to %d ms", ms);
    return true;
}

// The sound's thread works out every sound of the world again and again, resting what is left of 15 ms: up to 66 rounds a second, while the
// world they follow moves with the frames. Its rounds start further apart. It rests with the lock of the sounds held, so a rest ends when
// somebody wants that lock, or waits for one more round.
constexpr std::uint32_t kSleep = 0x92ECA0, kRoundWanted = 0xAA31C1A;
std::chrono::milliseconds g_round{0};
std::atomic<bool> g_round_waited{false};

void on_round_rest(gta6rt_guest_frame* f, void*) {
    static std::chrono::steady_clock::time_point began = std::chrono::steady_clock::now();  // the sound's thread alone comes here
    f->rax = gta6rt_isa_call_guest4(g_base + kSleep, f->rcx, 0, 0, 0);
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(began + g_round - std::chrono::steady_clock::now()).count();
        if (left <= 0 || g_round_waited.exchange(false) || in_image<std::uint8_t>(kRoundWanted)) break;
        gta6rt_isa_call_guest4(g_base + kSleep, static_cast<std::uint64_t>(std::min<long long>(left, 10)), 0, 0, 0);
    }
    began = std::chrono::steady_clock::now();
}

void on_round_wait(gta6rt_guest_frame* f, void*) {
    g_round_waited.store(true);
    f->rax = gta6rt_isa_call_guest4(g_base + kSleep, f->rcx, 0, 0, 0);
}

bool fewer_rounds_of_sound() {
    constexpr std::uint8_t kRest[] = {0xE8, 0x44, 0x93, 0x38, 0xFE}, kWaits[][5] = {{0xE8, 0xD9, 0x48, 0x09, 0x00}, {0xE8, 0x15, 0x47, 0x09, 0x00}};
    constexpr std::uint32_t kRestCall = 0x25A5957, kWaitCalls[] = {0x89A3C2, 0x89A586};
    g_round = std::chrono::milliseconds(std::min(asked_number("GTA6RT_TITLE_SOUND_ROUND_MS"), 100));
    if (!holds(kRestCall, Bytes(kRest, kRest + 5)) || !holds(kWaitCalls[0], Bytes(kWaits[0], kWaits[0] + 5)) || !holds(kWaitCalls[1], Bytes(kWaits[1], kWaits[1] + 5)))
        return false;
    const gta6rt_gva wait = thunk(&on_round_wait, "title!wait for a round"), rest = thunk(&on_round_rest, "title!rest between rounds");
    return wait && rest && gta6rt_isa_retarget_call(g_base + kWaitCalls[0], kWaits[0], wait) == GTA6RT_OK &&
           gta6rt_isa_retarget_call(g_base + kWaitCalls[1], kWaits[1], wait) == GTA6RT_OK && gta6rt_isa_retarget_call(g_base + kRestCall, kRest, rest) == GTA6RT_OK;
}

void choose(const char* text) {
    std::lock_guard lk(g_mu);
    if (const std::string refused = g_graphics.choose(text ? text : ""); !refused.empty()) say("graphics settings not taken: %s", refused.c_str());
    if (g_values) g_values->hold(g_graphics.held(g_step));
}

}  // namespace

void install_fixes(std::uint64_t exe_base, const std::string& state_dir) {
    g_base = exe_base;
    struct Change {
        const char* what;
        bool (*make)();
    };
    const auto make = [](std::initializer_list<Change> changes) {
        for (const Change& c : changes) say("%s: %s", c.what, c.make() ? "done" : "NOT done, the title's code there is another");
    };
    const char* fixes = std::getenv("GTA6RT_TITLE_FIXES");
    if (!fixes || std::strcmp(fixes, "off"))
        make({{"range allocator under its lock", &lock_the_range_allocator},
              {"range allocator refuses the broken link", &refuse_the_broken_link},
              {"sound mixer gives its lock back", &unlock_the_sound_mixer},
              {"larger job pool", &enlarge_the_job_pool},
              {"loader rests when memory is refused", &rest_the_loader}});
    if (asked_number("GTA6RT_TITLE_STEP_MS") > 66) make({{"the world keeps time in long frames", &keep_the_time}});
    if (asked_number("GTA6RT_TITLE_SOUND_ROUND_MS") > 15) make({{"fewer rounds of sound", &fewer_rounds_of_sound}});
    const int lines = asked_number("GTA6RT_TITLE_LINES"), menu_lines = asked_number("GTA6RT_TITLE_MENU_LINES");
    // Its own 1080 lines too: the title keeps the size in its settings file and would read an earlier run's 720 back from there.
    const bool world = lines == 720 || lines == 936 || lines == 1080, menus = menu_lines >= 720 && menu_lines < 2160 && menu_lines % 9 == 0;
    if ((world || menus) && allow_smaller_pictures()) {
        if (world) make({{"the size of the world's picture", &set_the_world_size}});
        if (menus) make({{"a smaller picture for the menus", &show_the_menus_smaller}});
    }

    if (!state_dir.empty()) {
        g_file = state_dir + "/title-graphics.txt";
        std::ifstream in(g_file, std::ios::binary);
        g_filed.assign(std::istreambuf_iterator<char>(in), {});
        g_graphics.recall(g_filed);
    }
    g_values = new Values(reinterpret_cast<std::uint8_t*>(g_base), &peek);
    choose(std::getenv("GTA6RT_TITLE_GRAPHICS"));
    make({{"graphics settings", &take_the_settings},
          {"graphics settings while it runs", &take_changes},
          {"drawn size", &take_the_drawn_size},
          {"people, cars, shadows", &take_the_world},
          {"memory for streamed textures", &lower_the_budget}});
}

}  // namespace host::title

extern "C" void gta6rt_title_least_step(int step) {
    using namespace host::title;
    g_least_step.store(std::clamp(step, 0, Graphics::kSteps), std::memory_order_relaxed);
}

extern "C" void gta6rt_title_graphics_set(const char* choice) {
    host::title::choose(choice);
    host::title::g_changed.store(true, std::memory_order_release);
}

extern "C" void gta6rt_title_drawn_size(int* width, int* height) {
    const std::uint64_t drawn = host::title::g_drawn.load(std::memory_order_relaxed);
    *width = static_cast<int>(drawn >> 32);
    *height = static_cast<int>(drawn & 0xFFFFFFFF);
}
