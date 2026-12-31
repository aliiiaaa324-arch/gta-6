// title_fixes.cpp against an image of our own: small functions stand at the places it changes, begin with the bytes it expects there and
// are called as guest code. Runs where guest code does (iOS and its Simulator: FEXCore). Nothing of the title is in it.
#include "../src/title_fixes.h"
#include "../src/title_graphics.h"

#include <gta6rt/isa.h>
#include <gta6rt/os.h>

#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kImage = 0xABCF000;
constexpr std::uint32_t kLockObject = 0x76B8E70, kDetail = 0xA15E200, kPoolCaller = 0x5ADA15C, kSet = 0x1000, kPlain = 0x2000;
constexpr std::uint32_t kLoader = 0x7BC5D90, kUsed = 0x98D26D8, kBudget = 0x9C3E060, kRefused = 0x98D26D0, kKinds = 0x98D26E0, kPool = 0x1E6C110;
constexpr std::uint32_t kStep = 0x2226040, kWay = 0x102FFA0, kTurn = 0x4B4FC60, kAim = 0x2C8FE70, kFifteenth = 0x6159EC0, kEighteen = 0x615D84C, kTen = 0x6159BD0;
constexpr std::uint32_t kSleep = 0x92ECA0, kRest = 0x25A5957, kWaits[] = {0x89A3C2, 0x89A586}, kRoundWanted = 0xAA31C1A;
constexpr std::uint32_t kStart = 0x19F4DF0, kDevice = 0xA9437B8, kApplySize = 0x2243520, kScreen = 0xA9438CC, kSetScreen = 0x2478130, kChanged = 0xD8C3A0, kLeftOver = 0x247AF22, kCalls = 0x4000;
constexpr std::uint32_t kResetAsked = 0x75DE420, kFrameEnds = 0x23CF529, kMethods = 0x3000, kPeople = 0x6DD5870;
std::uint8_t* g_image;

std::uint64_t at(std::uint32_t rva) { return reinterpret_cast<std::uint64_t>(g_image) + rva; }

void lay(std::uint32_t rva, std::initializer_list<Bytes> parts) {
    for (const Bytes& p : parts) std::memcpy(g_image + rva, p.data(), p.size()), rva += p.size();
}

Bytes address(std::uint64_t v) {
    Bytes b(8);
    std::memcpy(b.data(), &v, 8);
    return b;
}

// The displacement of an operand that ends at `next`.
Bytes to(std::uint32_t target, std::uint32_t next) {
    const std::uint32_t d = target - next;
    Bytes b(4);
    std::memcpy(b.data(), &d, 4);
    return b;
}

std::uint64_t call(std::uint64_t target, std::initializer_list<std::uint64_t> arguments) {
    gta6rt_guest_args a{};
    for (std::uint64_t v : arguments) a.args[a.count++] = v;
    gta6rt_guest_ret r{};
    CHECK(gta6rt_isa_call_guest(target, &a, &r) == GTA6RT_OK);
    return r.rax;
}

void build_the_image() {
    // Every register a callee may change is changed: what stands in front of a function must not rely on them.
    const Bytes kSpoil = {0x48, 0xC7, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x48, 0x89, 0xC1, 0x48, 0x89, 0xC2, 0x49, 0x89, 0xC0,
                          0x49, 0x89, 0xC1, 0x49, 0x89, 0xC2, 0x49, 0x89, 0xC3, 0xC3};
    lay(0x4B40, {{0xF0, 0xFF, 0x01}, kSpoil});     // lock: lock inc dword [rcx]
    lay(0x4D9DAB0, {{0xF0, 0xFF, 0x09}, kSpoil});  // unlock: lock dec dword [rcx]
    // slot_ensure(this, size, slot): 1,000,000 times the lock's depth + size + slot[1] + slot[0]
    lay(0xBC0380, {{0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x41, 0x8B, 0x68, 0x04, 0x4C, 0x89, 0xC7},
                   {0x48, 0xB8}, address(at(kLockObject)), {0x8B, 0x00, 0x69, 0xC0, 0x40, 0x42, 0x0F, 0x00},
                   {0x01, 0xD0, 0x01, 0xE8, 0x03, 0x07, 0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D, 0x5F, 0x5E, 0xC3}});
    lay(0xAD52DB, {{0x66, 0x39, 0x0D, 0x4E, 0x9D, 0x5B, 0x08, 0x74, 0x0A}});
    lay(0x5267747, {{0x0F, 0x84, 0xAE, 0x05, 0x00, 0x00}});
    lay(0x5267C7F, {{0x48, 0x89, 0xF9, 0x48, 0x81, 0xC4, 0x68, 0x04, 0x00, 0x00, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C,
                     0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC5, 0xF8, 0x77, 0xE9, 0x13, 0x5E, 0xB3, 0xFF}});
    lay(kPoolCaller, {{0x48, 0x83, 0xEC, 0x28, 0xE8, 0xDB, 0x4D, 0x5F, 0xFF, 0x48, 0x83, 0xC4, 0x28, 0xC3}});
    lay(0x50CEF40, {{0x41, 0x8D, 0x04, 0x11, 0xC3}});  // lookup(table, buckets, hash, default): default + buckets
    // pass(pool): one more turn, in pool[8]
    lay(0x2590E60, {{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54}, {0xFF, 0x41, 0x08, 0x8B, 0x41, 0x08},
                    {0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3}});
    // apply(manager, block, flag): copies the block to manager + 0x848, returns the flag
    lay(0x1D70C40, {{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53},
                    {0x48, 0x89, 0xD6, 0x48, 0x8D, 0xB9, 0x48, 0x08, 0x00, 0x00, 0xB9, 0xF8, 0x06, 0x00, 0x00, 0xFC, 0xF3, 0xA4, 0x44, 0x89, 0xC0},
                    {0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3}});
    lay(0x4F6C90, {{0x8B, 0x91, 0x40, 0x08, 0x00, 0x00, 0xB0, 0x01}, {0x89, 0xD0, 0x83, 0xC0, 0x05, 0xC3}});  // needs_update: manager[840h] + 5
    lay(kSet, {{0x41, 0xB8, 0x01, 0x00, 0x00, 0x00, 0x48, 0xB8}, address(at(0x1D70C40)), {0xFF, 0xE0}});         // set: apply(…, 1)
    lay(0x26192A0, {{0x56, 0x48, 0x81, 0xEC, 0x10, 0x02, 0x00, 0x00}, {0x48, 0x81, 0xC4, 0x10, 0x02, 0x00, 0x00, 0x5E, 0xC3}});
    lay(0x2473680, {{0x8A, 0x05, 0x9A, 0xAD, 0x16, 0x05, 0xC3}});  // reset asked: mov al, [kResetAsked]
    lay(kFrameEnds, {{0x48, 0x83, 0xEC, 0x28, 0x48, 0xB8}, address(at(kMethods)), {0xFF, 0x90, 0xA0, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3}});
    lay(kPool, {{0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54}, {0x48, 0x89, 0xC8, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3}});  // its first argument
    lay(0x28EF680, {{0x41, 0x56, 0x56, 0x57, 0x53}, {0x44, 0x89, 0x0A, 0x8B, 0x44, 0x24, 0x48, 0x41, 0x89, 0x00, 0x5B, 0x5F, 0x5E, 0x41, 0x5E, 0xC3}});
    // step(passed*, out*, -, limited): min(1/15, passed), or passed itself
    lay(kStep, {{0x45, 0x84, 0xC9, 0x74, 0x51, 0xC5, 0xFA, 0x10, 0x1D, 0x73, 0x3E, 0xF3, 0x03}, {0xC5, 0xFA, 0x10, 0x01, 0xC5, 0xE2, 0x5D, 0xC0, 0xC5, 0xFA, 0x11, 0x02, 0xC3}});
    lay(kStep + 0x56, {{0xC5, 0xFA, 0x10, 0x01, 0xC5, 0xFA, 0x11, 0x02, 0xC3}});
    // way, turn, aim(step*, share*): 18 or 10 times the step; the last one in four floats
    lay(kWay, {{0xC5, 0xFA, 0x10, 0x01, 0xC5, 0xFA, 0x59, 0x0D}, to(kEighteen, kWay + 12), {0xC5, 0xFA, 0x11, 0x0A, 0xC3}});
    lay(kTurn, {{0xC5, 0xFA, 0x10, 0x09, 0xC5, 0xF2, 0x59, 0x0D}, to(kTen, kTurn + 12), {0xC5, 0xFA, 0x11, 0x0A, 0xC3}});
    lay(kAim, {{0xC5, 0x7A, 0x10, 0x09, 0xC5, 0xFA, 0x10, 0x05}, to(kTen, kAim + 12), {0xC5, 0xB2, 0x59, 0xC0, 0xC4, 0xE2, 0x79, 0x18, 0xC0, 0xC5, 0xF8, 0x11, 0x02, 0xC3}});
    const float constants[] = {1.0f / 15, 18, 10};
    std::memcpy(g_image + kFifteenth, &constants[0], 4), std::memcpy(g_image + kEighteen, &constants[1], 4), std::memcpy(g_image + kTen, &constants[2], 4);
    // start(device): copies the 1E8h bytes of the device's description to kDevice
    lay(kStart, {{0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x70, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x60, 0x48, 0x89, 0xCA},
                 {0x48, 0x8D, 0x0D, 0xAE, 0xE9, 0xF4, 0x08, 0x41, 0xB8, 0xE8, 0x01, 0x00, 0x00},
                 {0x48, 0x89, 0xCF, 0x48, 0x89, 0xD6, 0x44, 0x89, 0xC1, 0xFC, 0xF3, 0xA4},  // mov rdi, rcx; mov rsi, rdx; mov ecx, r8d; cld; rep movsb
                 {0xC5, 0xF8, 0x28, 0x74, 0x24, 0x60, 0x48, 0x83, 0xC4, 0x70, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0xC3}});
    // apply_size(settings): the size in the settings becomes the screen's
    lay(kApplySize, {{0x56, 0x57, 0x55, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x90},
                     {0x8B, 0x0D, 0x9B, 0x03, 0x70, 0x08, 0x8B, 0x86, 0x04, 0x02, 0x00, 0x00, 0x39, 0xC1, 0x75, 0x0D, 0x8B, 0x96, 0x08, 0x02, 0x00, 0x00, 0xE8, 0xEA, 0x4B,
                      0x23, 0x00, 0xEB, 0x20, 0x8B, 0xBE, 0x08, 0x02, 0x00, 0x00, 0x8B, 0x2D, 0x7C, 0x03, 0x70, 0x08, 0x89, 0xC1, 0x89, 0xFA, 0xE8, 0xD3, 0x4B, 0x23, 0x00,
                      0x39, 0xFD, 0x74, 0x07, 0xB1, 0x01, 0xE8, 0x38, 0x8E, 0xB4, 0xFE},
                     {0x48, 0x83, 0xC4, 0x20, 0x5D, 0x5F, 0x5E, 0xC3}});
    lay(kSetScreen, {{0x89, 0x0D}, to(kScreen, kSetScreen + 6), {0x89, 0x15}, to(kScreen + 4, kSetScreen + 12), {0xC3}});
    lay(kChanged, {{0xFF, 0x05}, to(kCalls, kChanged + 6), {0x88, 0x0D}, to(kCalls + 4, kChanged + 12), {0xC3}});  // counts, and keeps cl
    lay(kLeftOver, {{0x48, 0x89, 0xC8}, {0x48, 0x3D, 0xFF, 0xFF, 0x1F, 0x00, 0x76, 0x01, 0xCC}, {0xB8, 0x05, 0x00, 0x00, 0x00, 0xC3}});
    // Three functions that call Sleep with their first argument.
    for (const std::uint32_t site : {kRest, kWaits[0], kWaits[1]})
        lay(site - 4, {{0x48, 0x83, 0xEC, 0x28, 0xE8}, to(kSleep, site + 5), {0x48, 0x83, 0xC4, 0x28, 0xC3}});
}

template <class T>
T& in(void* p, std::uint32_t offset) { return *reinterpret_cast<T*>(static_cast<std::uint8_t*>(p) + offset); }

void on_plain(gta6rt_guest_frame* f, void* user) { f->rax = gta6rt_isa_call_guest4(*static_cast<gta6rt_gva*>(user), f->rcx, f->rdx, 0, 0) + 1000; }

// A detour whose moved bytes hold a RIP-relative operand, and one whose bytes are others.
void test_detour() {
    in<std::uint32_t>(g_image, kPlain + 0x100) = 7;
    const Bytes entry = {0x8B, 0x05, 0xFA, 0x00, 0x00, 0x00};  // mov eax, [rip + 0FAh]; add eax, ecx; ret
    lay(kPlain, {entry, {0x01, 0xC8, 0xC3}});
    static gta6rt_gva original;
    const gta6rt_thunk_desc d{GTA6RT_THUNK_FRAME, reinterpret_cast<const void*>(&on_plain), &original, "test!plain"};
    gta6rt_gva target = 0;
    CHECK(gta6rt_isa_make_thunk(&d, &target) == GTA6RT_OK && gta6rt_isa_is_stub(target) && !gta6rt_isa_is_stub(at(kPlain)));
    const Bytes before(g_image + kPlain, g_image + kPlain + 16);
    const Bytes other = {0x8B, 0x05, 0xFB, 0x00, 0x00, 0x00};
    const std::uint8_t rip = 2;
    CHECK(gta6rt_isa_detour(at(kPlain), other.data(), other.size(), &rip, 1, target, &original) == GTA6RT_E_BAD_FORMAT);
    CHECK(!std::memcmp(before.data(), g_image + kPlain, before.size()));
    CHECK(gta6rt_isa_detour(at(kPlain), entry.data(), entry.size(), &rip, 1, target, &original) == GTA6RT_OK);
    CHECK(call(at(kPlain), {5}) == 1012 && call(original, {6}) == 13);
}

void test_faults() {
    std::uint32_t slot[2] = {40, 2};
    CHECK(call(at(0xBC0380), {0, 300, reinterpret_cast<std::uint64_t>(slot)}) == 1000342);  // held once while it runs
    CHECK(in<std::uint32_t>(g_image, kLockObject) == 0);
    CHECK(g_image[0xAD52DB + 7] == 0x76 && in<std::uint32_t>(g_image, 0x5267747 + 2) == 0x532);
    CHECK(call(at(kPoolCaller), {0, 12, 0x2B868553, 500}) == 2048);
    CHECK(call(at(kPoolCaller), {0, 0, 0x2B868553, 3000}) == 4096 && call(at(kPoolCaller), {0, 0, 0x2B868553, 5000}) == 5000);
    CHECK(call(at(kPoolCaller), {0, 12, 0x2B868554, 500}) == 512);
}

// The loader's thread waits a moment when the turn before was refused memory and changed nothing, and only then.
void test_loader() {
    alignas(16) static std::uint8_t loader[0xC000];
    in<std::uint64_t>(g_image, kLoader) = reinterpret_cast<std::uint64_t>(loader);
    std::uint32_t turns = 0;
    const auto shortest = [&](std::uint8_t* pool, bool changes = false) {
        auto least = std::chrono::steady_clock::duration::max();
        for (int i = 0; i < 20; ++i) {
            in<std::uint64_t>(g_image, kUsed) += changes ? 65536 : 0;
            const auto began = std::chrono::steady_clock::now();
            const std::uint64_t r = call(at(0x2590E60), {reinterpret_cast<std::uint64_t>(pool)});
            if (i) least = std::min(least, std::chrono::steady_clock::now() - began);
            if (pool == loader + 0xB0) CHECK(r == ++turns);
        }
        return least;
    };
    constexpr auto kRest = std::chrono::milliseconds(1);
    in<std::uint64_t>(g_image, kBudget) = in<std::uint64_t>(g_image, kUsed) = 1u << 30;
    CHECK(shortest(loader + 0xB0) < kRest);  // nothing was refused
    in<std::uint8_t>(g_image, kRefused) = 1;
    CHECK(shortest(loader + 0xB0) >= kRest);
    CHECK(shortest(loader + 0xB0, true) < kRest && shortest(loader + 0x200) < kRest);
    loader[0xBBE8] = 1;  // another thread waits for the turn to end
    CHECK(shortest(loader + 0xB0) < kRest);
    loader[0xBBE8] = 0, loader[0x10] = 1;
    CHECK(shortest(loader + 0xB0) < kRest);
    in<std::uint64_t>(g_image, kLoader) = 0;
    CHECK(shortest(loader + 0x400) < kRest);
}

// The world takes the time that passed, up to the longest step; no share of a way is over the whole.
void test_time() {
    const auto of = [](std::uint32_t function, float value, std::uint64_t limited) {
        float out[4] = {-1, -1, -1, -1};
        call(at(function), {reinterpret_cast<std::uint64_t>(&value), reinterpret_cast<std::uint64_t>(out), 0, limited});
        if (function == kAim) CHECK(out[1] == out[0] && out[2] == out[0] && out[3] == out[0]);
        return out[0];
    };
    CHECK(of(kStep, 0.02f, 1) == 0.02f && of(kStep, 0.12f, 1) == 0.12f && of(kStep, 0.5f, 1) == 0.15f && of(kStep, 0.5f, 0) == 0.5f);
    CHECK(of(kWay, 0.02f, 0) == 0.02f * 18 && of(kWay, 0.12f, 0) == 1);
    CHECK(of(kTurn, 0.05f, 0) == 0.5f && of(kTurn, 0.12f, 0) == 1);
    CHECK(of(kAim, 0.05f, 0) == 0.5f && of(kAim, 0.12f, 0) == 1);
    CHECK(in<float>(g_image, kFifteenth) == 1.0f / 15);
}

int g_sleeps = 0;
void on_sleep(gta6rt_guest_frame* f, void*) {
    ++g_sleeps;
    std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<std::uint32_t>(f->rcx)));
}

// Rounds of sound start 60 ms apart, and sooner when somebody wants the lock or waits for a round.
void test_rounds() {
    const auto rest = [] {
        g_sleeps = 0;
        const auto began = std::chrono::steady_clock::now();
        call(at(kRest - 4), {2});
        return std::chrono::steady_clock::now() - began;
    };
    rest();
    CHECK(rest() >= std::chrono::milliseconds(59) && g_sleeps > 1);
    in<std::uint8_t>(g_image, kRoundWanted) = 1;
    CHECK((rest(), g_sleeps == 1));
    in<std::uint8_t>(g_image, kRoundWanted) = 0;
    for (const std::uint32_t site : kWaits) {
        call(at(site - 4), {1});
        CHECK((rest(), g_sleeps == 1));
    }
    CHECK((rest(), g_sleeps > 1));
}

// The world's picture gets its size at the title's own place, the menus' picture before anything is made from it; both only ever smaller.
void test_sizes() {
    alignas(16) std::uint8_t settings[0x220] = {}, device[0x1E8];
    in<std::uint32_t>(settings, 0x204) = 1920, in<std::uint32_t>(settings, 0x208) = 1080;
    in<std::uint32_t>(g_image, kScreen + 4) = 1080;
    const auto screen = [&] {
        call(at(kApplySize), {reinterpret_cast<std::uint64_t>(settings)});
        return std::pair(in<std::uint32_t>(g_image, kScreen), in<std::uint32_t>(g_image, kScreen + 4));
    };
    CHECK(screen() == std::pair(1280u, 720u) && in<std::uint32_t>(settings, 0x204) == 1280 && in<std::uint32_t>(settings, 0x208) == 720);
    CHECK(in<std::uint32_t>(g_image, kCalls) == 1 && g_image[kCalls + 4] == 1);
    CHECK(screen() == std::pair(1280u, 720u) && in<std::uint32_t>(g_image, kCalls) == 1);  // not told again of what did not change

    const auto menus = [&](std::uint32_t width, std::uint32_t lines, std::uint8_t shown) {
        for (std::size_t i = 0; i < sizeof device; ++i) device[i] = static_cast<std::uint8_t>(i * 7);
        in<std::uint32_t>(device, 0x134) = width, in<std::uint32_t>(device, 0x138) = lines, device[0x13C] = shown;
        call(at(kStart), {reinterpret_cast<std::uint64_t>(device)});
        CHECK(!std::memcmp(g_image + kDevice, device, sizeof device) && device[0x133] == static_cast<std::uint8_t>(0x133 * 7) && device[0x1E7] == static_cast<std::uint8_t>(0x1E7 * 7));
        return std::pair(in<std::uint32_t>(g_image, kDevice + 0x134), in<std::uint32_t>(g_image, kDevice + 0x138));
    };
    CHECK(menus(3840, 2160, 1) == std::pair(1920u, 1080u));
    CHECK(menus(3840, 2160, 0) == std::pair(3840u, 2160u) && menus(1280, 720, 1) == std::pair(1280u, 720u));
    CHECK(call(at(kLeftOver), {49u << 20}) == 5 && call(at(kLeftOver), {1000}) == 5);
}

// The pool keeps the size it was asked for; what may be handed out of it, in all and to each kind, is lowered.
void test_budget() {
    constexpr std::uint64_t kMiB = 1 << 20;
    const std::uint64_t own[] = {1029, 96, 100, 80, 100, 16, 8, 16, 1, 0};
    in<std::uint64_t>(g_image, kBudget) = 3977 * kMiB;
    for (int k = 0; k < 10; ++k) in<std::uint64_t>(g_image, kKinds + k * 8) = own[k] * kMiB;
    CHECK(call(at(kPool), {3977}) == 3977);
    CHECK(in<std::uint64_t>(g_image, kBudget) == 2048 * kMiB);
    for (int k = 0; k < 10; ++k) {
        const std::uint64_t now = in<std::uint64_t>(g_image, kKinds + k * 8);
        CHECK(now % 65536 == 0 && now * 3977 <= own[k] * kMiB * 2048 && (now + 65536) * 3977 > own[k] * kMiB * 2048);
    }
    CHECK(call(at(kPool), {1}) == 1 && in<std::uint64_t>(g_image, kBudget) == 2048 * kMiB);  // once
}

// The title asks at the end of a frame whether its resources are to be made anew: it gets its own answer, and then what is chosen is held.
void test_world() {
    in<std::uint64_t>(g_image, kMethods + 0xA0) = at(0x2473680);
    in<std::uint64_t>(g_image, 0x983C0E0) = 1;  // a renderer
    in<float>(g_image, kPeople) = 1;
    const auto ends = [&] { return call(at(kFrameEnds), {}) & 0xFF; };
    CHECK(ends() == 0 && in<float>(g_image, kPeople) == 0.25f);
    gta6rt_title_graphics_set("lightest;people=all");
    in<std::uint8_t>(g_image, kResetAsked) = 1;
    CHECK(ends() == 1 && in<float>(g_image, kPeople) == 0.25f);
    in<std::uint8_t>(g_image, kResetAsked) = 0;
    CHECK(call(at(0x2473680), {}) == 0 && in<float>(g_image, kPeople) == 0.25f);  // asked from elsewhere
    CHECK(ends() == 0 && in<float>(g_image, kPeople) == 1);
    in<std::uint64_t>(g_image, 0x983C0E0) = 0;
}

void test_settings(const std::string& kept) {
    alignas(16) static std::uint8_t manager[0x2500];
    std::uint64_t vtable[16] = {};
    vtable[8] = at(kSet);
    in<std::uint64_t>(manager, 0) = reinterpret_cast<std::uint64_t>(vtable);
    alignas(16) std::uint8_t block[host::title::kSettingsBlock] = {};
    in<std::int32_t>(block, 0x4A8) = 1;    // global illumination
    in<float>(block, 0x524) = 1;           // detail distance
    in<std::int32_t>(block, 0x654) = 1920;
    const auto current = [&](std::uint32_t offset) -> std::uint8_t* { return manager + 0x848 + offset; };
    const auto drawn = [&] {
        std::int32_t w = 0, h = 0;
        const std::uint64_t r = call(at(0x28EF680), {0, reinterpret_cast<std::uint64_t>(&w), reinterpret_cast<std::uint64_t>(&h), 1920, 1080});
        CHECK(static_cast<std::int32_t>(r) == h);
        return std::pair(w, h);
    };
    const auto ask = [&] { return call(at(0x4F6C90), {reinterpret_cast<std::uint64_t>(manager)}); };

    // At the start: what is chosen goes in, the rest and the flag through.
    CHECK(call(at(0x1D70C40), {reinterpret_cast<std::uint64_t>(manager), reinterpret_cast<std::uint64_t>(block), 77}) == 77);
    CHECK(in<std::int32_t>(current(0x4A8), 0) == 0 && in<float>(current(0x524), 0) < 1 && in<std::int32_t>(current(0x654), 0) == 1920);
    CHECK(drawn() == std::pair(960, 544));
    CHECK(access(kept.c_str(), R_OK) == 0);

    // While it runs: the detail distance is held.
    in<std::int32_t>(manager, 0x840) = 30;
    in<float>(g_image, kDetail) = 1;
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == in<float>(current(0x524), 0));

    // A change waits while the title has one of its own under way; the drawn size waits for the title's frame reset.
    gta6rt_title_graphics_set("game");
    manager[0x2488] = 1;
    CHECK(ask() == 35 && in<std::int32_t>(current(0x4A8), 0) == 0);
    manager[0x2488] = 0;
    CHECK(ask() == 35 && in<std::int32_t>(current(0x4A8), 0) == 1 && in<float>(current(0x524), 0) == 1);
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 1);
    CHECK(drawn() == std::pair(960, 544));
    call(at(0x26192A0), {});
    CHECK(drawn() == std::pair(1920, 1080));  // the title's own answer

    // Too heavy a scene: far details go from the next frame on, and come back with the number the title had last.
    gta6rt_title_graphics_set("game;lighter=on");
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 1);
    gta6rt_scene_step_set(2);
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 0.25f);
    gta6rt_scene_step_set(0);
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 1);
    gta6rt_title_least_step(2);  // a hot phone
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 0.25f);
    gta6rt_title_least_step(0);
    CHECK(ask() == 35 && in<float>(g_image, kDetail) == 1);
}

}  // namespace

int main() {
    gta6rt_isa_config cfg{};
    CHECK(gta6rt_isa_init(&cfg) == GTA6RT_OK);
#if defined(__x86_64__)
    constexpr int kProt = PROT_READ | PROT_WRITE | PROT_EXEC;
#else
    constexpr int kProt = PROT_READ | PROT_WRITE;  // guest code is only read here
#endif
    void* p = mmap(nullptr, kImage, kProt, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) return std::printf("title_fixes_test: FAIL, no memory\n"), 1;
    g_image = static_cast<std::uint8_t*>(p);
    build_the_image();
    const char* tmp = std::getenv("TMPDIR");
    std::string dir = std::string(tmp && *tmp ? tmp : "/tmp") + "/title-fixes-XXXXXX";
    CHECK(mkdtemp(dir.data()) != nullptr);
    const std::string kept = dir + "/title-graphics.txt";
    setenv("GTA6RT_TITLE_GRAPHICS", "lightest;people=few", 1);
    setenv("GTA6RT_TITLE_STREAM_MIB", "2048", 1);
    setenv("GTA6RT_TITLE_STEP_MS", "150", 1);
    setenv("GTA6RT_TITLE_SOUND_ROUND_MS", "60", 1);
    setenv("GTA6RT_TITLE_LINES", "720", 1);
    setenv("GTA6RT_TITLE_MENU_LINES", "1080", 1);
    const gta6rt_thunk_desc sleep{GTA6RT_THUNK_FRAME, reinterpret_cast<const void*>(&on_sleep), nullptr, "test!Sleep"};
    gta6rt_gva sleeps = 0;
    CHECK(gta6rt_isa_make_thunk(&sleep, &sleeps) == GTA6RT_OK);
    lay(kSleep, {{0x48, 0xB8}, address(sleeps), {0xFF, 0xE0}});

    test_detour();
    host::title::install_fixes(at(0), dir);
    test_faults();
    test_sizes();
    test_budget();
    test_loader();
    test_time();
    test_rounds();
    test_world();
    test_settings(kept);

    unlink(kept.c_str());
    rmdir(dir.c_str());
    std::printf("title_fixes_test: %s, %d checks, %d failed\n", g_failed ? "FAIL" : "PASS", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
