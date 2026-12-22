#pragma once

// The objects of this module that the title calls.
//
// x86_64: the title calls the C++ vtables of the classes directly, so nothing here adds anything.
// arm64:  the title is translated x86-64 and cannot call arm64 vtables. A class the title gets to hold derives from
//         GuestFacing<Class>, a subobject whose first word points at a table of guest-callable thunks (a GuestVtable).
//         The title is handed the subobject's address, every slot gets it back as `this`, and the object's own
//         reference count is the one the title's AddRef and Release move.
//
// A table is built from the C++ methods, in the order of the interface:
//
//   using Guest = rt::gdk::GuestObjects<Device, Reading>;   // the classes of this file the title holds
//   const rt::gdk::GuestVtable kReadingTable{GDK_UNKNOWN_SLOTS(Reading), GDK_METHOD_SLOT(Guest, Reading, GetDevice), ...};
//   const void* const* Reading::guest_table() { return kReadingTable.data(); }
//
// A method slot passes its arguments on unchanged except for objects of the file: an `I*` the title passes is a
// subobject's address and becomes the host pointer, and an `I**` the method fills is written as the subobject's address.
// An IUnknown*, or an interface no class of the file implements, is the title's own object and is passed on as it is.
// A `void**` chosen by a REFIID names no class: such a slot is a function of its own (GDK_METHOD_SLOT_AS, hand_over).

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include <unknwn.h>

#include "guest_vtable.h"

namespace rt::gdk {

#if defined(__x86_64__) && !defined(GTA6RT_FRAME_FORCE_THUNKS)

template <class Object, class Face = Object>
struct GuestFacing {};

template <class I, class Fn, class Object>
I* callback_object(Fn, Object* object) {
    return object;
}

#else

// `Face` names the table. An object the title holds by two addresses (two interfaces that are two bases) derives from one GuestFacing per
// face.
template <class Object, class Face = Object>
struct GuestFacing {
    GuestFacing() : guest_vtable(Face::guest_table()) {}
    GuestFacing(const GuestFacing&) = delete;
    GuestFacing& operator=(const GuestFacing&) = delete;
    const void* const* guest_vtable;  // must stay the first word: it is what the title calls through
};

// The address the title holds `object` by, and back. Arithmetic on the address alone: nothing is read, and null stays null.
template <class Object, class Face = Object>
void* to_guest(Object* object) {
    return static_cast<GuestFacing<Object, Face>*>(object);
}
template <class Object, class Face = Object>
Object* from_guest(const void* guest) {
    return static_cast<Object*>(static_cast<GuestFacing<Object, Face>*>(const_cast<void*>(guest)));
}

// The result of a creating call whose out parameter is a void**: `host` is the interface pointer `Iface` the method wrote.
template <class Object, class Iface>
HRESULT hand_over(HRESULT hr, void* host, void** guest_out) {
    if (guest_out) *guest_out = SUCCEEDED(hr) && host ? to_guest(static_cast<Object*>(static_cast<Iface*>(host))) : nullptr;
    return hr;
}

// `object` as a callback of the title takes it: by its guest address when `fn` is guest code, by the host pointer when it is a host
// function, which gta6rt::guest::invoke calls directly.
template <class I, class Fn, class Object>
I* callback_object(Fn fn, Object* object) {
    if (gta6rt_isa_is_guest_code(static_cast<gta6rt_gva>(reinterpret_cast<uintptr_t>(fn))) != 0)
        return static_cast<I*>(to_guest(object));
    return object;
}

// IUnknown. A QueryInterface the object accepts answers with the same subobject: its table serves every interface it answers for.
template <class Object>
HRESULT STDMETHODCALLTYPE guest_query_interface(void* self, REFIID riid, void** ppv) {
    void* host = nullptr;
    const HRESULT hr = from_guest<Object>(self)->QueryInterface(riid, ppv ? &host : nullptr);
    if (ppv) *ppv = SUCCEEDED(hr) && host ? self : nullptr;
    return hr;
}
template <class Object, class Face = Object>
ULONG STDMETHODCALLTYPE guest_add_ref(void* self) {
    return from_guest<Object, Face>(self)->AddRef();
}
template <class Object, class Face = Object>
ULONG STDMETHODCALLTYPE guest_release(void* self) {
    return from_guest<Object, Face>(self)->Release();
}

namespace detail {

// I for I, I* and I**.
template <class T>
struct Pointee {
    using type = T;
};
template <class T>
struct Pointee<T*> : Pointee<T> {};

// The first of Objects that implements interface I; void when none does.
template <class I, class... Objects>
struct ImplementerOf {
    using type = void;
};
template <class I, class First, class... Rest>
struct ImplementerOf<I, First, Rest...>
    : std::conditional_t<std::is_base_of_v<I, First> && !std::is_same_v<std::remove_cv_t<I>, ::IUnknown>, std::type_identity<First>,
                         ImplementerOf<I, Rest...>> {};

// One parameter: what the title passes (Wire), what the method is given (get) and what the title gets back (the destructor).
template <class T, class Object>
struct GuestParam {
    using Wire = T;
    explicit GuestParam(T v) : value(static_cast<T>(v)) {}
    T get() { return static_cast<T>(value); }
    T value;
};
template <class I, class Object>
    requires(!std::is_void_v<Object>)
struct GuestParam<I*, Object> {
    using Wire = void*;
    explicit GuestParam(void* guest) : value(from_guest<Object>(guest)) {}
    I* get() { return value; }
    I* value;
};
template <class I, class Object>
    requires(!std::is_void_v<Object>)
struct GuestParam<I**, Object> {
    using Wire = void**;
    explicit GuestParam(void** guest_out) : out(guest_out) {}
    ~GuestParam() {
        if (out && value != untouched()) *out = to_guest(static_cast<Object*>(value));
    }
    I** get() { return out ? &value : nullptr; }
    static I* untouched() { return reinterpret_cast<I*>(~uintptr_t{0}); }  // a method that does not write leaves the title's word alone
    void** out;
    I* value = untouched();
};

// The index of a virtual method in its vtable. Itanium C++ ABI: a pointer to a virtual member function holds the byte offset, with the
// virtual flag in the low bit of the second word on arm64 and of the first on x86-64.
template <class Method>
int vtable_index(Method method) {
    struct {
        uintptr_t pointer, adjustment;
    } bits;
    static_assert(sizeof bits == sizeof method);
    std::memcpy(&bits, &method, sizeof bits);
#if defined(__x86_64__)
    return (bits.pointer & 1) != 0 ? static_cast<int>((bits.pointer - 1) / sizeof(void*)) : -1;
#else
    return (bits.adjustment & 1) != 0 ? static_cast<int>(bits.pointer / sizeof(void*)) : -1;
#endif
}

}  // namespace detail

template <class... Objects>
struct GuestObjects {
    template <class T>
    using Param = detail::GuestParam<T, typename detail::ImplementerOf<typename detail::Pointee<T>::type, Objects...>::type>;
};

// The function behind a method slot: call(self, arguments as the title passes them).
template <class Guest, class Object, auto Method>
struct GuestMethod;
template <class Guest, class Object, class C, class R, class... A, R (STDMETHODCALLTYPE C::*Method)(A...)>
struct GuestMethod<Guest, Object, Method> {
    static R STDMETHODCALLTYPE call(void* self, typename Guest::template Param<A>::Wire... args) {
        return run(from_guest<Object>(self), typename Guest::template Param<A>(args)...);
    }

private:
    static R run(Object* object, typename Guest::template Param<A>&&... params) { return (object->*Method)(params.get()...); }
};

#define GDK_UNKNOWN_SLOTS(Object)                                                                                      \
    GDK_SLOT(::rt::gdk::guest_query_interface<Object>), GDK_SLOT(::rt::gdk::guest_add_ref<Object>),                    \
        GDK_SLOT(::rt::gdk::guest_release<Object>)
// The slot of Object::Method, served by `function` instead of the method itself.
#define GDK_METHOD_SLOT_AS(Object, Method, ...)                                                                        \
    ::rt::gdk::Slot {                                                                                                  \
        reinterpret_cast<const void*>(&__VA_ARGS__), GDK_FRAME_OF(__VA_ARGS__), #Object "::" #Method,                  \
            ::rt::gdk::detail::vtable_index(&Object::Method)                                                           \
    }
#define GDK_METHOD_SLOT(Guest, Object, Method)                                                                         \
    GDK_METHOD_SLOT_AS(Object, Method, ::rt::gdk::GuestMethod<Guest, Object, &Object::Method>::call)

#endif

}  // namespace rt::gdk
