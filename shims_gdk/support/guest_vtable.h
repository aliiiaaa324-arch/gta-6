#pragma once

// Guest-facing function pointers for the GDK shims (see include/gta6rt/frame_adapter.hpp).
//
// x86_64: the guest calls host functions directly, so a table row or a vtable slot is the ms_abi function pointer.
// arm64:  guest code is translated x86-64, so each row and slot needs a thunk that reads the Win64 register frame
//         and calls the typed host function. GDK_FRAME_OF(f) is that adapter, GDK_SLOT(f) a vtable slot carrying it.
//
// A GuestVtable keeps the host pointers in its array from the start (the unit tests call slots natively) and, on arm64,
// materialize_guest_vtables() (called by gta6rt_shims_gdk_register) replaces them with guest-callable thunk addresses: host
// code must never call an object through such a table. The array address never changes, so objects can point at it from static
// initialisers. A slot without an adapter becomes a trap thunk that logs its name when called.

#include <cstddef>
#include <mutex>
#include <vector>

#include <gta6rt/frame_adapter.hpp>

#include "shims.h"

// A function pointer the title handed to the host (a callback) is called through this: guest code on arm64 is
// entered through the ISA, a host function (or any x86_64 call) is called directly. See gta6rt::guest::invoke.
#ifndef GDK_INVOKE_CALLBACK
#define GDK_INVOKE_CALLBACK(fn, ...) ::gta6rt::guest::invoke((fn), __VA_ARGS__)
#endif

namespace rt::gdk {

struct Slot {
    const void* native;
    gta6rt_frame_handler frame;
    const char* name;
    int index = -1;  // the method's index in its C++ interface when the slot was made from one (guest_facing.h), else -1
};

#define GDK_SLOT(...) \
    ::rt::gdk::Slot { reinterpret_cast<const void*>(&__VA_ARGS__), GDK_FRAME_OF(__VA_ARGS__), #__VA_ARGS__ }

#if defined(__x86_64__) && !defined(GTA6RT_FRAME_FORCE_THUNKS)

template <size_t N>
class GuestVtable {
public:
    template <class... S>
    GuestVtable(S... s) : data_{s.native...} {
        static_assert(sizeof...(S) == N);
    }
    operator const void* const*() const { return data_; }
    const void* const* data() const { return data_; }
    static constexpr size_t size() { return N; }

private:
    const void* data_[N];
};

inline void materialize_guest_vtables() {}

#else

namespace detail {
struct VtableRecord {
    const Slot* slots;
    const void** data;
    size_t count;
};
inline std::vector<VtableRecord>& vtable_registry() {
    static auto* r = new std::vector<VtableRecord>;
    return *r;
}
inline const void* guest_address(const Slot& s) {
    const gta6rt_gva a = ::gta6rt::frame::make_guest_address(s.native, s.frame, s.name);
    if (a) return reinterpret_cast<const void*>(static_cast<uintptr_t>(a));
    gta6rt_thunk_desc d{};
    d.kind = GTA6RT_THUNK_TRAP;
    d.fn = nullptr;
    d.user = nullptr;
    d.debug_name = s.name;
    gta6rt_gva out = 0;
    return gta6rt_isa_make_thunk(&d, &out) == GTA6RT_OK ? reinterpret_cast<const void*>(static_cast<uintptr_t>(out)) : nullptr;
}
}  // namespace detail

template <size_t N>
class GuestVtable {
public:
    template <class... S>
    GuestVtable(S... s) : slots_{s...}, data_{s.native...} {
        static_assert(sizeof...(S) == N);
        detail::vtable_registry().push_back({slots_, data_, N});
    }
    GuestVtable(const GuestVtable&) = delete;
    GuestVtable& operator=(const GuestVtable&) = delete;
    operator const void* const*() const { return data_; }
    const void* const* data() const { return data_; }
    static constexpr size_t size() { return N; }

private:
    Slot slots_[N];
    const void* data_[N];
};

// Replaces every registered vtable's host pointers with guest-callable thunks. Idempotent; needs the ISA.
inline void materialize_guest_vtables() {
    static std::once_flag once;
    std::call_once(once, [] {
        for (const auto& r : detail::vtable_registry())
            for (size_t i = 0; i < r.count; ++i) r.data[i] = detail::guest_address(r.slots[i]);
    });
}

#endif

template <class... S>
GuestVtable(S...) -> GuestVtable<sizeof...(S)>;

}  // namespace rt::gdk
