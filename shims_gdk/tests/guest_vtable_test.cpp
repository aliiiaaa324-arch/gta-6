// Host-only check of support/guest_vtable.h on x86_64: a GuestVtable holds the host function pointers unchanged, so
// the existing x86_64 behaviour of the COM vtables is preserved. (The arm64 half needs the ISA; it is compile-checked.)
#include <cstdio>
#include <iterator>

#include "guest_vtable.h"

namespace {
int one(void*) { return 1; }
int two(void*, int a) { return 2 + a; }
void three(void*) {}
template <int N> int templ(void*) { return N; }

const rt::gdk::GuestVtable kV{GDK_SLOT(one), GDK_SLOT(two), GDK_SLOT(three), GDK_SLOT(templ<7>)};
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
    rt::gdk::materialize_guest_vtables();  // no-op on x86_64
    check(v[0] == reinterpret_cast<const void*>(&one), "unchanged after materialize");
    std::printf("guest_vtable_test: %s\n", failed ? "FAILED" : "PASS");
    return failed;
}
