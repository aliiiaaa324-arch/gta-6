// Host-only test of include/gta6rt/frame_adapter.hpp: builds fake Win64 register frames and checks that the typed
// host functions see the right arguments and that results land in the right registers. It also fakes
// gta6rt_isa_call_guest to check how guest::call packs a Win64 call. No guest code runs.
// guest::invoke dispatches host/guest pointers only on arm64; force it on so this x86_64 build covers it too.
#define GTA6RT_GUEST_INVOKE_TEST 1
#include <gta6rt/frame_adapter.hpp>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

int g_failed = 0;
int g_checks = 0;
#define CHECK(c)                                                       \
    do {                                                               \
        ++g_checks;                                                    \
        if (!(c)) {                                                    \
            ++g_failed;                                                \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);   \
        }                                                              \
    } while (0)

using namespace gta6rt::frame;

struct Small {
    int32_t x, y;
};
struct Big {
    int64_t a, b, c;
};
struct Tiny {
    uint8_t v;
};

// A frame whose stack has the return address at stack[0], then 4 shadow slots, then the stack arguments.
struct Fake {
    uint64_t stack[24] = {};
    gta6rt_guest_frame f{};
    Fake() { f.rsp = reinterpret_cast<uint64_t>(stack); }
    void set_stack_arg(unsigned index, uint64_t v) { stack[5 + (index - 4)] = v; }
};

// ---- guest -> host ----------------------------------------------------------------------------------------------

int64_t sum6(int a, int64_t b, uint8_t c, void* p, int e, int g) {
    return a + b + c + static_cast<int64_t>(reinterpret_cast<uintptr_t>(p)) + e * 10 + g * 100;
}
double mixed(int a, float b, double c, int d, float e, double g) {
    return a + b + c + d + e + g;
}
int sum_small(Small s, int k) { return s.x * 100 + s.y * 10 + k; }
int64_t sum_big(Big b, const Big& r) { return b.a + b.b + b.c + r.a + r.b + r.c; }
Tiny tiny_ret(Tiny t) { return Tiny{static_cast<uint8_t>(t.v + 1)}; }
Small small_ret(int a) { return Small{a, a + 1}; }
Big big_ret(int a, int b) { return Big{a, b, a + b}; }
bool is_odd(int v) { return (v & 1) != 0; }
int32_t negative(int a) { return -a; }
float halve(float v) { return v / 2; }
void* ptr_ret(int v) { return reinterpret_cast<void*>(static_cast<uintptr_t>(v)); }
enum class Color : int16_t { Red = -2, Blue = 7 };
Color pick(bool blue) { return blue ? Color::Blue : Color::Red; }
int noexcept_fn(int a) noexcept { return a + 1; }
int varargs_fn(const char*, ...) { return 0; }
static int g_void_seen = 0;
void void_fn(int a, int b) { g_void_seen = a * 10 + b; }

void test_guest_to_host() {
    {
        Fake t;
        t.f.rcx = 1;
        t.f.rdx = 2;
        t.f.r8 = 0x1ff;  // uint8_t: only the low byte counts
        t.f.r9 = 1000;
        t.set_stack_arg(4, 5);
        t.set_stack_arg(5, 6);
        frame_handler<&sum6>(&t.f, nullptr);
        CHECK(static_cast<int64_t>(t.f.rax) == 1 + 2 + 0xff + 1000 + 50 + 600);
        CHECK(t.f.ret_is_float == 0);
    }
    {
        Fake t;  // int a, float b, double c, int d, float e (stack), double g (stack)
        t.f.rcx = 1;
        const float b = 0.5f;
        uint32_t bb;
        std::memcpy(&bb, &b, 4);
        t.f.xmm1 = bb;
        const double c = 2.25;
        std::memcpy(&t.f.xmm2, &c, 8);
        t.f.r9 = 4;
        const float e = 8.0f;
        uint32_t eb;
        std::memcpy(&eb, &e, 4);
        t.set_stack_arg(4, eb);
        const double g = 16.5;
        uint64_t gb;
        std::memcpy(&gb, &g, 8);
        t.set_stack_arg(5, gb);
        frame_handler<&mixed>(&t.f, nullptr);
        double r;
        std::memcpy(&r, &t.f.xmm0_ret, 8);
        CHECK(r == 1 + 0.5 + 2.25 + 4 + 8.0 + 16.5);
        CHECK(t.f.ret_is_float == 1);
    }
    {
        Fake t;  // an 8-byte aggregate arrives in the register by value
        Small s{3, 4};
        std::memcpy(&t.f.rcx, &s, 8);
        t.f.rdx = 5;
        frame_handler<&sum_small>(&t.f, nullptr);
        CHECK(static_cast<int>(t.f.rax) == 345);
    }
    {
        Fake t;  // a 24-byte aggregate arrives as a pointer to a copy; a reference is a pointer
        Big a{1, 2, 3}, b{10, 20, 30};
        t.f.rcx = reinterpret_cast<uint64_t>(&a);
        t.f.rdx = reinterpret_cast<uint64_t>(&b);
        frame_handler<&sum_big>(&t.f, nullptr);
        CHECK(static_cast<int64_t>(t.f.rax) == 66);
    }
    {
        Fake t;  // 1-byte aggregate in and out
        t.f.rcx = 0xabcdef41;
        frame_handler<&tiny_ret>(&t.f, nullptr);
        CHECK((t.f.rax & 0xff) == 0x42);
    }
    {
        Fake t;  // 8-byte aggregate return goes in rax
        t.f.rcx = 9;
        frame_handler<&small_ret>(&t.f, nullptr);
        Small r;
        std::memcpy(&r, &t.f.rax, 8);
        CHECK(r.x == 9 && r.y == 10);
    }
    {
        Fake t;  // a 24-byte return goes through the hidden pointer in rcx; the visible arguments shift by one
        Big out{};
        t.f.rcx = reinterpret_cast<uint64_t>(&out);
        t.f.rdx = 3;
        t.f.r8 = 4;
        frame_handler<&big_ret>(&t.f, nullptr);
        CHECK(out.a == 3 && out.b == 4 && out.c == 7);
        CHECK(t.f.rax == reinterpret_cast<uint64_t>(&out));
    }
    {
        Fake t;
        t.f.rcx = 0x100;  // low byte is what `bool` reads
        frame_handler<&is_odd>(&t.f, nullptr);
        CHECK(t.f.rax == 0);
        t.f.rcx = 0x101;
        frame_handler<&is_odd>(&t.f, nullptr);
        CHECK(t.f.rax == 1);
    }
    {
        Fake t;  // a 32-bit negative result is sign extended into rax; the 32-bit input ignores the high half
        t.f.rcx = 0xdeadbeef00000005ull;
        frame_handler<&negative>(&t.f, nullptr);
        CHECK(static_cast<int64_t>(t.f.rax) == -5);
    }
    {
        Fake t;
        const float v = 3.0f;
        uint32_t vb;
        std::memcpy(&vb, &v, 4);
        t.f.xmm0 = vb;
        frame_handler<&halve>(&t.f, nullptr);
        float r;
        const uint32_t rb = static_cast<uint32_t>(t.f.xmm0_ret);
        std::memcpy(&r, &rb, 4);
        CHECK(r == 1.5f && t.f.ret_is_float == 1);
    }
    {
        Fake t;
        t.f.rcx = 0x1234;
        frame_handler<&ptr_ret>(&t.f, nullptr);
        CHECK(t.f.rax == 0x1234);
    }
    {
        Fake t;  // enum with a negative 16-bit underlying type
        t.f.rcx = 0;
        frame_handler<&pick>(&t.f, nullptr);
        CHECK(static_cast<int64_t>(t.f.rax) == -2);
        t.f.rcx = 1;
        frame_handler<&pick>(&t.f, nullptr);
        CHECK(t.f.rax == 7);
    }
    {
        Fake t;
        t.f.rcx = 41;
        frame_handler<&noexcept_fn>(&t.f, nullptr);
        CHECK(t.f.rax == 42);
    }
    {
        Fake t;
        t.f.rcx = 4;
        t.f.rdx = 2;
        frame_handler<&void_fn>(&t.f, nullptr);
        CHECK(g_void_seen == 42);
    }
    CHECK(frame_of<&varargs_fn>() == nullptr);
    CHECK(frame_of<&sum6>() != nullptr);
    CHECK(frame_of<&noexcept_fn>() != nullptr);
}

// ---- host -> guest ----------------------------------------------------------------------------------------------

gta6rt_guest_args g_seen;
gta6rt_gva g_target = 0;
gta6rt_guest_ret g_reply{};

}  // namespace

// "Guest code" for the invoke test: addresses in [0x8000, 0x10000), as if registered with gta6rt_isa_register_guest_code.
extern "C" int gta6rt_isa_is_guest_code(gta6rt_gva addr) { return addr >= 0x8000 && addr < 0x10000; }

extern "C" gta6rt_status gta6rt_isa_call_guest(gta6rt_gva target, const gta6rt_guest_args* args, gta6rt_guest_ret* out) {
    g_target = target;
    g_seen = *args;
    *out = g_reply;
    return GTA6RT_OK;
}

namespace {

void test_host_to_guest() {
    using namespace gta6rt::guest;
    {
        g_reply = {};
        g_reply.rax = 0x1ffull;
        const int r = call<int, int, float, double, void*, int64_t>(0x4000, -3, 1.5f, 2.5, reinterpret_cast<void*>(0x77), -9);
        CHECK(g_target == 0x4000);
        CHECK(g_seen.count == 5);
        CHECK(static_cast<int64_t>(g_seen.args[0]) == -3);
        CHECK(g_seen.float_mask == ((1u << 1) | (1u << 2)));
        float fb;
        const uint32_t fbits = static_cast<uint32_t>(g_seen.args[1]);
        std::memcpy(&fb, &fbits, 4);
        CHECK(fb == 1.5f);
        double db;
        std::memcpy(&db, &g_seen.args[2], 8);
        CHECK(db == 2.5);
        CHECK(g_seen.args[3] == 0x77);
        CHECK(static_cast<int64_t>(g_seen.args[4]) == -9);
        CHECK(r == 0x1ff);
    }
    {
        g_reply = {};
        g_reply.rax = 0x100;
        CHECK(call<bool>(1) == false);  // bool reads the low byte only
        g_reply.rax = 0x101;
        CHECK(call<bool>(1) == true);
    }
    {
        g_reply = {};
        const float v = 6.5f;
        uint32_t vb;
        std::memcpy(&vb, &v, 4);
        g_reply.xmm0_lo = vb;
        CHECK(call<float>(1) == 6.5f);
        const double d = -1.25;
        std::memcpy(&g_reply.xmm0_lo, &d, 8);
        CHECK(call<double>(1) == -1.25);
    }
    {
        g_reply = {};
        Small s{7, 8};
        Big b{1, 2, 3};
        call<void, Small, Big, Tiny>(2, s, b, Tiny{9});
        Small seen;
        std::memcpy(&seen, &g_seen.args[0], 8);
        CHECK(seen.x == 7 && seen.y == 8);
        CHECK(g_seen.args[1] != 0 && g_seen.args[1] != 2);  // a pointer to the 24-byte copy
        CHECK((g_seen.args[2] & 0xff) == 9);
        CHECK(g_seen.count == 3);
    }
    {
        g_reply = {};  // a hidden return pointer takes slot 0 and shifts the rest
        call<Big, int>(3, 5);
        CHECK(g_seen.count == 2);
        CHECK(g_seen.args[0] != 0);
        CHECK(g_seen.args[1] == 5);
    }
    {
        g_reply = {};
        g_reply.rax = 1;
        Fn<bool(int, void*)> cb(gta6rt_gva{0x9000});
        CHECK(static_cast<bool>(cb));
        CHECK(cb(11, nullptr) == true);
        CHECK(g_target == 0x9000 && g_seen.args[0] == 11 && g_seen.count == 2);
        Fn<void()> none;
        CHECK(!none);
        CHECK(none == nullptr);
        static_assert(sizeof(Fn<int(int)>) == 8);
        static_assert(std::is_trivially_copyable_v<Fn<int(int)>>);
    }
}

int host_add(int a, int b) { return a + b + 100; }
bool host_flag(void* ctx, uint16_t port) { return ctx != nullptr && port == 7; }
void host_scale(void*, float, double) {}

// A pointer to guest code goes through the ISA, a pointer to host code is called directly.
void test_invoke() {
    using namespace gta6rt::guest;
    const auto guest_ptr = [](auto fn_type, uintptr_t address) {
        return reinterpret_cast<decltype(fn_type)>(address);
    };
    {
        g_target = 0;
        CHECK(invoke(&host_add, 2, 3) == 105);  // host: direct, the ISA is not entered
        CHECK(g_target == 0);
        int one = 1;
        CHECK(invoke(&host_flag, &one, 7) == true);  // int literal 7 converts to uint16_t like a normal call
        CHECK(g_target == 0);
    }
    {
        g_reply = {};
        g_reply.rax = 42;
        CHECK(invoke(guest_ptr(&host_add, 0x9000), 2, 3) == 42);
        CHECK(g_target == 0x9000);
        CHECK(g_seen.count == 2 && g_seen.args[0] == 2 && g_seen.args[1] == 3);
    }
    {
        g_reply = {};
        g_reply.rax = 0xffffff01ull;  // bool comes back from al only
        int one = 1;
        CHECK(invoke(guest_ptr(&host_flag, 0x8000), &one, 9) == true);
        CHECK(g_target == 0x8000 && g_seen.count == 2 && g_seen.args[1] == 9);
        g_reply.rax = 0xffffff00ull;
        CHECK(invoke(guest_ptr(&host_flag, 0xffff), &one, 9) == false);
    }
    {
        g_reply = {};
        invoke(guest_ptr(&host_scale, 0xa000), nullptr, 1.5f, 2.5);
        CHECK(g_target == 0xa000 && g_seen.count == 3);
        CHECK(g_seen.float_mask == ((1u << 1) | (1u << 2)));
    }
}

}  // namespace

int main() {
    test_guest_to_host();
    test_host_to_guest();
    test_invoke();
    std::printf("frame_adapter_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
