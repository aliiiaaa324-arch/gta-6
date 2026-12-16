// Host-only check of support/guest_vtable.h on x86_64: a GuestVtable holds the host function pointers unchanged, so
// the existing x86_64 behaviour of the COM vtables is preserved. (The arm64 half needs the ISA; it is compile-checked.)
#include <cstdio>
#include <iterator>

#include "guest_vtable.h"

#if !defined(__x86_64__)
// arm64: stands in for the ISA so materialize_guest_vtables() can be checked without guest code.
namespace {
int g_thunks = 0, g_traps = 0;
}
extern "C" gta6rt_status gta6rt_isa_make_thunk(const gta6rt_thunk_desc* d, gta6rt_gva* out) {
    ++g_thunks;
    if (d->kind == GTA6RT_THUNK_TRAP) ++g_traps;
    *out = 0x7000 + 16 * static_cast<gta6rt_gva>(g_thunks);
    return GTA6RT_OK;
}
#endif

namespace {
int one(void*) { return 1; }
int varargs_slot(void*, ...) { return 0; }
int two(void*, int a) { return 2 + a; }
void three(void*) {}
template <int N> int templ(void*) { return N; }

const rt::gdk::GuestVtable kV{GDK_SLOT(one), GDK_SLOT(two), GDK_SLOT(three), GDK_SLOT(templ<7>)};
const rt::gdk::GuestVtable kV2{GDK_SLOT(one), GDK_SLOT(varargs_slot)};
static_assert(std::size(kV) == 4);
static_assert(rt::gdk::GuestVtable<4>::size() == 4);
}  // namespace

int main() {
    int failed = 0;
    const void* const* v = kV;
    auto check = [&](bool c, const char* what) {
        if (!c) {
            ++failed;
            std::printf("FAIL %s\n", what);
        }
    };
    check(v == kV.data(), "implicit conversion is data()");
    check(v[0] == reinterpret_cast<const void*>(&one), "slot 0 is the host function");
    check(v[1] == reinterpret_cast<const void*>(&two), "slot 1");
    check(v[3] == reinterpret_cast<const void*>(&templ<7>), "template slot");
    check(reinterpret_cast<int (*)(void*)>(const_cast<void*>(v[3]))(nullptr) == 7, "call through the slot");
    rt::gdk::materialize_guest_vtables();
#if defined(__x86_64__)
    check(v[0] == reinterpret_cast<const void*>(&one), "x86_64: unchanged after materialize");
#else
    // arm64: every slot becomes a thunk address; the varargs slot (no frame adapter) becomes a trap thunk.
    check(v[0] != reinterpret_cast<const void*>(&one), "arm64: slot 0 is now a thunk");
    for (int i = 0; i < 4; ++i) check(reinterpret_cast<uintptr_t>(v[i]) >= 0x7000, "arm64: every slot is a thunk address");
    check(reinterpret_cast<uintptr_t>(kV2.data()[1]) >= 0x7000, "arm64: varargs slot is a trap thunk");
    check(g_traps == 1, "arm64: exactly one trap thunk");
    check(g_thunks == 6, "arm64: one thunk per slot (4 + 2)");
    rt::gdk::materialize_guest_vtables();
    check(g_thunks == 6, "arm64: materialize is idempotent");
#endif
    std::printf("guest_vtable_test: %s\n", failed ? "FAILED" : "PASS");
    return failed;
}
