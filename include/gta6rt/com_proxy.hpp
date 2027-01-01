#pragma once

/*
 * COM proxies for the arm64 (FEXCore) backend, header-only C++17.
 *
 * On x86_64 the guest calls a host COM object's virtual methods directly: the object's vtable is host code in the guest's
 * calling convention (ms_abi). On arm64 the guest is translated x86-64 code, so it cannot call arm64 vtable slots, and
 * it cannot be given a host object at all. Every interface pointer that crosses to the guest is therefore a *proxy*:
 *
 *     Proxy { const void* const* vtable;  ... host interface pointer, host IUnknown*, guest reference count }
 *
 * whose vtable holds one guest-callable thunk per slot. A slot's thunk reads the Win64 frame, turns the proxy in `this`
 * (and every interface pointer among the arguments) back into the host objects, calls the host's virtual method with
 * the typed arguments, and wraps interface pointers the method hands back (T** and REFIID + void** out-parameters).
 *
 * Contract with the including translation unit: `::IUnknown` and `::GUID` are declared (the compat headers do that),
 * and the host objects are built with RTTI (dynamic_cast moves between interfaces of one object).
 *
 * Interfaces are described by generated code (tools/gen_com_slots.py) as specialisations of InterfaceTraits<I>:
 *
 *     template <> struct InterfaceTraits<ID3D12Device> {
 *         static constexpr Guid iid = make_guid(...);
 *         static constexpr const char* name = "ID3D12Device";
 *         template <class Leaf> static void slots(SlotList& out) {     // parent's slots first, then this interface's own
 *             InterfaceTraits<ID3D12Object>::slots<Leaf>(out);
 *             GTA6RT_COM_SLOT(out, Leaf, ID3D12Device, GetNodeCount, UINT (ID3D12Device::*)(void));
 *         }
 *     };
 *
 * Reference counting: a proxy holds exactly one reference on its host object while the guest holds any. A reference the
 * host hands over (an out-parameter, QueryInterface) moves into the guest's count; the host's pointer stays valid as
 * long as the guest's count is non-zero.
 */

#include <atomic>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include <gta6rt/frame_adapter.hpp>
#include <gta6rt/host_object.h>

// The GUID type of the including TU (REFIID is a reference to it). The compat headers declare ::GUID.
#ifndef GTA6RT_COM_GUID_TYPE
#define GTA6RT_COM_GUID_TYPE ::GUID
#endif

namespace gta6rt::com {

struct Guid {
    uint32_t d1;
    uint16_t d2, d3;
    uint8_t d4[8];
};
constexpr Guid make_guid(uint32_t a, uint16_t b, uint16_t c, uint8_t d0, uint8_t d1, uint8_t d2, uint8_t d3, uint8_t d4,
                         uint8_t d5, uint8_t d6, uint8_t d7) {
    return Guid{a, b, c, {d0, d1, d2, d3, d4, d5, d6, d7}};
}
inline bool operator==(const Guid& a, const Guid& b) { return std::memcmp(&a, &b, sizeof(Guid)) == 0; }

inline Guid guid_from(const void* guid16) {
    Guid g;
    std::memcpy(&g, guid16, sizeof g);
    return g;
}

// An interface type: complete and derived from IUnknown. (std::is_base_of needs a complete type, and parameters of
// functions the frame adapter sees may point at types that are only declared.)
template <class T, class = void>
struct IsComImpl : std::false_type {};
template <class T>
struct IsComImpl<T, std::void_t<decltype(sizeof(T))>> : std::bool_constant<std::is_class_v<T> && std::is_base_of_v<::IUnknown, T>> {};
template <class T>
inline constexpr bool IsCom = IsComImpl<T>::value;

constexpr int32_t kEPointer = static_cast<int32_t>(0x80004003u);
constexpr int32_t kENoInterface = static_cast<int32_t>(0x80004002u);

// Where the objects are among the arguments of a method, read from the method's own signature (spec_of below). The typed
// handlers convert a call whole; this is for code that handles a call by itself on host objects (d3d12_vulkan's Xbox-ABI
// proxies keep their own code for the slots the console changes): it needs the proxies among the words turned into host
// objects before it runs (unwrap_words) and the object it hands out turned into a proxy after (publish_out).
struct SlotSpec {
    static constexpr uint8_t kNone = 0xFF;
    uint32_t in_objects = 0;        // bit K: argument K (0-based, `this` not counted) is an interface pointer
    uint8_t out_arg = kNone;        // the argument that receives a new object: `void**` after a REFIID, or `T**`
    bool out_by_riid = false;       // true: the REFIID in argument out_arg-1 names the interface; false: it is T of `T**`
    bool hidden_return = false;     // the result is a struct written through a hidden pointer: the argument words start one later
    const Guid* out_iid = nullptr;  // for `T**`: the iid of T
};

// What the code that hands a call to a typed handler (forward_frame) knows of it already, so that the handler does not find it out
// again. For the title's own calls there is none: a guest-callable slot passes null. Every look-up that is left out is a mutex, a hash
// table, a guarded read and a dynamic_cast, on a path that runs for every state change and draw the title records.
struct KnownCall {
    void* self = nullptr;     // the object that takes the call, as a pointer to the very interface whose table the handler is from
    uint32_t host_words = 0;  // bit K: argument K (0-based, `this` not counted) is a host object already, of the parameter's interface
};

struct SlotInfo {
    gta6rt_frame_handler frame;  // its second parameter: a const KnownCall*, or null
    const char* name;
    SlotSpec spec;
};
using SlotList = std::vector<SlotInfo>;

template <class I>
struct InterfaceTraits;  // generated; IUnknown is below

struct Proxy;

struct InterfaceDesc {
    Guid iid;
    const char* name;
    const void* const* vtable;
    // Wraps a host pointer of exactly this interface type; `owned` = the caller hands over one reference.
    const void* (*wrap)(void* iface, bool owned);
};

inline constexpr uint32_t kProxyMagic = 0x58585043;  // "CPXX"

struct Proxy {
    const void* const* vtable;  // must stay first: it is what the guest sees
    uint32_t magic;
    uint32_t refs;              // the guest's count, guarded by the registry mutex
    void* iface;                // the host interface pointer, of the type desc->iid names
    ::IUnknown* unk;            // the host object's IUnknown for that pointer
    const InterfaceDesc* desc;
};

class Registry {
public:
    static Registry& get() {
        static Registry r;
        return r;
    }

    void add_desc(const InterfaceDesc* d) {
        std::lock_guard<std::mutex> l(mu_);
        descs_[key(d->iid)] = d;
    }
    const InterfaceDesc* find(const Guid& iid) const {
        std::lock_guard<std::mutex> l(mu_);
        const auto it = descs_.find(key(iid));
        return it == descs_.end() ? nullptr : it->second;
    }
    Proxy* lookup(const void* guest) const {
        std::lock_guard<std::mutex> l(mu_);
        const auto it = live_.find(guest);
        return it == live_.end() ? nullptr : it->second;
    }

    // Finds or makes the proxy of `iface` (a pointer of the type `desc` describes).
    Proxy* acquire(void* iface, ::IUnknown* unk, const InterfaceDesc* desc, bool owned, bool* existed) {
        std::lock_guard<std::mutex> l(mu_);
        const auto k = std::make_pair(iface, desc);
        const auto it = by_iface_.find(k);
        if (it != by_iface_.end()) {
            ++it->second->refs;
            *existed = true;
            return it->second;
        }
        auto* p = new Proxy{desc->vtable, kProxyMagic, 1, iface, unk, desc};
        by_iface_[k] = p;
        live_[p] = p;
        *existed = false;
        (void)owned;
        return p;
    }

    uint32_t add_ref(Proxy* p) {
        std::lock_guard<std::mutex> l(mu_);
        return ++p->refs;
    }

    // Drops one guest reference; at zero the proxy goes away and its host reference is released.
    uint32_t release(Proxy* p) {
        ::IUnknown* host = nullptr;
        uint32_t n;
        {
            std::lock_guard<std::mutex> l(mu_);
            n = --p->refs;
            if (n == 0) {
                by_iface_.erase(std::make_pair(p->iface, p->desc));
                live_.erase(p);
                host = p->unk;
                p->magic = 0;
            }
        }
        if (n == 0) {
            host->Release();
            delete p;
        }
        return n;
    }

    size_t live_count() const {
        std::lock_guard<std::mutex> l(mu_);
        return live_.size();
    }
    void note_foreign(const void* guest) {
        const uint64_t n = ++foreign_;
        if (n <= 8) std::fprintf(stderr, "[rt] com: guest passed %p, which is not a proxy of this host\n", guest);
    }
    uint64_t foreign_count() const { return foreign_.load(); }

    // Objects another layer built by hand (d3d12_vulkan's Xbox-ABI proxies for the queue, fence, heap and list are not in this
    // registry) are not foreign when that layer can say what they stand for: the resolver turns such a guest pointer into the
    // host object behind it, and unwrap() uses it before it calls a pointer foreign. It must return null for anything it does
    // not know and must not touch memory it has not checked.
    using ForeignResolver = ::IUnknown* (*)(uint64_t guest);
    void set_foreign_resolver(ForeignResolver r) { resolver_.store(r, std::memory_order_release); }
    ::IUnknown* resolve_foreign(uint64_t guest) const {
        const ForeignResolver r = resolver_.load(std::memory_order_acquire);
        return r ? r(guest) : nullptr;
    }

    // An object the host hands out that another layer shows the guest through its own proxy, not through this layer's: d3d12_vulkan's
    // device (an object's GetDevice returns the host device, but the title holds the Xbox-ABI device proxy and calls that table's
    // layout). The mapper gets the host pointer of the interface `riid` names and answers the pointer the guest is to receive, an
    // owned reference of the other layer's own, or null to leave the object to this layer. publish_object asks it first.
    using ObjectMapper = void* (*)(void* host, const Guid& riid);
    void set_object_mapper(ObjectMapper m) { mapper_.store(m, std::memory_order_release); }
    void* map_object(void* host, const Guid& riid) const {
        const ObjectMapper m = mapper_.load(std::memory_order_acquire);
        return m ? m(host, riid) : nullptr;
    }

    // Code of another layer that has already taken the proxies among a call's words back to the host objects (the Xbox-ABI proxies of
    // d3d12_vulkan work on host objects, as they do where the title holds them directly) and then hands the call to a typed handler
    // here opens a HostObjects scope: within it a pointer unwrap() cannot place (not a proxy of this layer, not a hand-built one) is
    // a host object already, not a complaint. Per thread, nestable; outside any scope such a pointer is foreign as before.
    static bool& host_objects_open() {
        static thread_local bool open = false;
        return open;
    }

private:
    using Key = std::array<uint8_t, sizeof(Guid)>;
    static Key key(const Guid& g) {
        Key k;
        std::memcpy(k.data(), &g, sizeof g);
        return k;
    }

    mutable std::mutex mu_;
    std::map<Key, const InterfaceDesc*> descs_;
    std::map<std::pair<void*, const InterfaceDesc*>, Proxy*> by_iface_;
    std::unordered_map<const void*, Proxy*> live_;
    std::atomic<uint64_t> foreign_{0};
    std::atomic<ForeignResolver> resolver_{nullptr};
    std::atomic<ObjectMapper> mapper_{nullptr};
};

inline const void* slot_address(const SlotInfo& s) {
#if !defined(__x86_64__) || defined(GTA6RT_FRAME_FORCE_THUNKS)
    return reinterpret_cast<const void*>(::gta6rt::frame::make_guest_address(nullptr, s.frame, s.name));
#else
    // x86_64 never uses proxies (the guest calls host vtables directly); the host-only tests call the handlers.
    return reinterpret_cast<const void*>(s.frame);
#endif
}

// See Registry::host_objects_open.
class HostObjects {
public:
    HostObjects() : previous_(Registry::host_objects_open()) { Registry::host_objects_open() = true; }
    ~HostObjects() { Registry::host_objects_open() = previous_; }
    HostObjects(const HostObjects&) = delete;
    HostObjects& operator=(const HostObjects&) = delete;

private:
    bool previous_;
};

template <class I>
const InterfaceDesc* desc_of();

// Wraps a host interface pointer for the guest. null stays null.
template <class I>
const void* wrap(I* iface, bool owned) {
    if (!iface) return nullptr;
    const InterfaceDesc* desc = desc_of<I>();
    ::IUnknown* unk = static_cast<::IUnknown*>(iface);
    bool existed = false;
    Proxy* p = Registry::get().acquire(static_cast<void*>(iface), unk, desc, owned, &existed);
    // A new proxy takes the reference the host handed over, or its own when the host only lent the pointer. An existing
    // proxy already holds one: a reference handed over again is given back.
    if (existed) {
        if (owned) unk->Release();
    } else if (!owned) {
        unk->AddRef();
    }
    return p;
}

// The host interface pointer behind a guest pointer; null for null and for anything that is not one of our proxies.
template <class T>
T* unwrap(uint64_t guest) {
    if (!guest) return nullptr;
    Registry& reg = Registry::get();
    Proxy* p = reg.lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(guest)));
    if (!p) {
        if (::IUnknown* hand_built = reg.resolve_foreign(guest)) {
            if constexpr (std::is_same_v<T, ::IUnknown>) {
                return hand_built;
            } else {
                return dynamic_cast<T*>(hand_built);  // null when the object behind it is not of that interface
            }
        }
        // A host object already; or one of the title's own, which host code cannot call.
        const void* const object = reinterpret_cast<const void*>(static_cast<uintptr_t>(guest));
        if (Registry::host_objects_open() && callable_host_object(object)) return reinterpret_cast<T*>(static_cast<uintptr_t>(guest));
        reg.note_foreign(reinterpret_cast<const void*>(static_cast<uintptr_t>(guest)));
        return nullptr;
    }
    if constexpr (std::is_same_v<T, ::IUnknown>) {
        return p->unk;
    } else {
        if (p->desc->iid == InterfaceTraits<T>::iid) return static_cast<T*>(p->iface);
        return dynamic_cast<T*>(p->unk);
    }
}

// The host interface pointer behind a guest pointer that is one of our proxies; null for null and for any other pointer,
// without the complaint unwrap() makes: callers use it to tell a proxy of this layer from an object the host made itself
// (or from one of the hand-built Xbox-ABI proxies of d3d12_vulkan, which are not in the registry).
inline void* host_pointer(uint64_t guest) {
    if (!guest) return nullptr;
    const Proxy* p = Registry::get().lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(guest)));
    return p ? p->iface : nullptr;
}

// An object the host made and the guest is about to receive through the out-parameter `*out`: a host pointer (an owned
// reference) of the interface `riid` names, which becomes that interface's proxy (or the other layer's, when the object mapper
// names one). An interface this layer has no table for
// is released and `*out` is cleared, so the guest never gets a host pointer it cannot call; the answer is then E_NOINTERFACE
// (0 otherwise, and for a null `*out`).
inline int32_t publish_object(void** out, const Guid& riid) {
    if (!out || !*out) return 0;
    if (void* mapped = Registry::get().map_object(*out, riid)) {  // the object has a proxy of another layer: the host reference is not kept
        static_cast<::IUnknown*>(*out)->Release();
        *out = mapped;
        return 0;
    }
    const InterfaceDesc* desc = Registry::get().find(riid);
    if (!desc) {
        std::fprintf(stderr, "[rt] com: no proxy table for the interface a call returned (iid %08x-%04x...)\n", riid.d1,
                     riid.d2);
        static_cast<::IUnknown*>(*out)->Release();
        *out = nullptr;
        return kENoInterface;
    }
    *out = const_cast<void*>(desc->wrap(*out, true));
    return 0;
}

// The argument words of a call (`words[0]` is the first argument after `this`) with every proxy of this layer among the
// interface pointers the spec names replaced by the host object it stands for: the way into code that handles a call by itself
// on host objects. Whatever is not one of this layer's proxies (a host object, a hand-built proxy of another layer, null) stays.
// The answer names the arguments that were replaced, as KnownCall::host_words does.
inline uint32_t unwrap_words(const SlotSpec& spec, uint64_t* words, unsigned count) {
    const unsigned shift = spec.hidden_return ? 1u : 0u;
    uint32_t replaced = 0;
    for (unsigned k = 0; k < 32 && k + shift < count; ++k) {
        if (!(spec.in_objects & (1u << k))) continue;
        if (void* host = host_pointer(words[k + shift])) {
            words[k + shift] = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(host));
            replaced |= 1u << k;
        }
    }
    return replaced;
}

// The way out of that code: it wrote the object it made through the out-parameter the spec names (the call's result is `hr`).
// A host object there becomes the proxy of the interface the call asked for (publish_object). An object the guest can already
// call (a proxy of this layer, or a hand-built one the resolver knows) stays; nothing is done after a failure. The answer is
// `hr`, or E_NOINTERFACE when the call asked for an interface this layer has no table for.
inline int32_t publish_out(const SlotSpec& spec, const uint64_t* words, unsigned count, int32_t hr) {
    if (hr < 0 || spec.out_arg == SlotSpec::kNone) return hr;
    const unsigned at = spec.out_arg + (spec.hidden_return ? 1u : 0u);
    if (at >= count) return hr;
    void** out = reinterpret_cast<void**>(static_cast<uintptr_t>(words[at]));
    if (!out || !*out) return hr;
    Registry& reg = Registry::get();
    if (reg.lookup(*out) || reg.resolve_foreign(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(*out)))) return hr;
    Guid riid{};
    if (spec.out_by_riid) {
        const uint64_t named = at > 0 ? words[at - 1] : 0;
        if (!named) return hr;
        riid = guid_from(reinterpret_cast<const void*>(static_cast<uintptr_t>(named)));
    } else {
        if (!spec.out_iid) return hr;
        riid = *spec.out_iid;
    }
    const int32_t published = publish_object(out, riid);
    return published < 0 ? published : hr;
}

// ---- IUnknown, implemented by the proxy ----------------------------------------------------------------------------

inline void ret_u64(gta6rt_guest_frame* f, uint64_t v) {
    f->rax = v;
    f->ret_is_float = 0;
}

inline void unknown_query_interface(gta6rt_guest_frame* f, void*) {
    Proxy* p = Registry::get().lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(f->rcx)));
    void** out = reinterpret_cast<void**>(static_cast<uintptr_t>(f->r8));
    if (!p || !f->rdx || !out) return ret_u64(f, static_cast<uint32_t>(kEPointer));
    *out = nullptr;
    const GTA6RT_COM_GUID_TYPE& riid = *reinterpret_cast<const GTA6RT_COM_GUID_TYPE*>(static_cast<uintptr_t>(f->rdx));
    const InterfaceDesc* desc = Registry::get().find(guid_from(&riid));
    if (!desc) return ret_u64(f, static_cast<uint32_t>(kENoInterface));
    void* raw = nullptr;
    const int32_t hr = static_cast<int32_t>(p->unk->QueryInterface(riid, &raw));
    if (hr < 0 || !raw) return ret_u64(f, static_cast<uint32_t>(hr < 0 ? hr : kENoInterface));
    *out = const_cast<void*>(desc->wrap(raw, true));
    ret_u64(f, 0);
}

inline void unknown_add_ref(gta6rt_guest_frame* f, void*) {
    Proxy* p = Registry::get().lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(f->rcx)));
    ret_u64(f, p ? Registry::get().add_ref(p) : 0);
}

inline void unknown_release(gta6rt_guest_frame* f, void*) {
    Proxy* p = Registry::get().lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(f->rcx)));
    ret_u64(f, p ? Registry::get().release(p) : 0);
}

template <>
struct InterfaceTraits<::IUnknown> {
    static constexpr Guid iid = make_guid(0, 0, 0, 0xC0, 0, 0, 0, 0, 0, 0, 0x46);
    static constexpr const char* name = "IUnknown";
    template <class Leaf>
    static void slots(SlotList& out) {
        out.push_back({&unknown_query_interface, "IUnknown::QueryInterface", SlotSpec{}});
        out.push_back({&unknown_add_ref, "IUnknown::AddRef", SlotSpec{}});
        out.push_back({&unknown_release, "IUnknown::Release", SlotSpec{}});
    }
};

template <class I>
const InterfaceDesc* desc_of() {
    static const InterfaceDesc* d = [] {
        static InterfaceDesc desc{};
        static std::vector<const void*> table;
        SlotList list;
        InterfaceTraits<I>::template slots<I>(list);
        for (const SlotInfo& s : list) table.push_back(slot_address(s));
        desc.iid = InterfaceTraits<I>::iid;
        desc.name = InterfaceTraits<I>::name;
        desc.vtable = table.data();
        desc.wrap = [](void* p, bool owned) -> const void* { return wrap<I>(static_cast<I*>(p), owned); };
        Registry::get().add_desc(&desc);
        return &desc;
    }();
    return d;
}

// Makes an interface known to QueryInterface and to REFIID + void** out-parameters before anything wraps it.
template <class I>
inline bool register_interface() {
    return desc_of<I>() != nullptr;
}

// ---- Methods -------------------------------------------------------------------------------------------------------

template <class PMF>
struct MethodTraits {
    static constexpr bool adaptable = false;
};
#define GTA6RT_COM_METHOD_TRAITS(QUAL)                                  \
    template <class R, class C, class... A>                             \
    struct MethodTraits<R (C::*)(A...) QUAL> {                          \
        static constexpr bool adaptable = true;                         \
        using Ret = R;                                                  \
        using Args = std::tuple<A...>;                                  \
        static constexpr size_t kCount = sizeof...(A);                  \
    };
GTA6RT_COM_METHOD_TRAITS()
GTA6RT_COM_METHOD_TRAITS(const)
GTA6RT_COM_METHOD_TRAITS(noexcept)
#if defined(__x86_64__)
// STDMETHODCALLTYPE is ms_abi on x86_64 (host-only tests of the generated tables build there).
#define GTA6RT_COM_METHOD_TRAITS_MS(QUAL)                               \
    template <class R, class C, class... A>                             \
    struct MethodTraits<R (__attribute__((ms_abi)) C::*)(A...) QUAL> {  \
        static constexpr bool adaptable = true;                         \
        using Ret = R;                                                  \
        using Args = std::tuple<A...>;                                  \
        static constexpr size_t kCount = sizeof...(A);                  \
    };
GTA6RT_COM_METHOD_TRAITS_MS()
GTA6RT_COM_METHOD_TRAITS_MS(const)
#undef GTA6RT_COM_METHOD_TRAITS_MS
#endif
#undef GTA6RT_COM_METHOD_TRAITS

// ---- Where the objects are among a method's arguments ----------------------------------------------------------------

// The role of argument `A` after `Prev`, with the same classes the argument codecs below use.
template <class A, class Prev>
struct ArgRole {
    using Plain = std::remove_cv_t<std::remove_reference_t<A>>;
    // `T*` with T an interface
    static constexpr bool object = std::is_pointer_v<Plain> && IsCom<std::remove_cv_t<std::remove_pointer_t<Plain>>>;
    // `REFIID riid, void** ppv`
    static constexpr bool riid_out =
        std::is_same_v<Plain, void**> && std::is_same_v<std::remove_cv_t<std::remove_reference_t<Prev>>, GTA6RT_COM_GUID_TYPE>;
    // `T**` with T an interface (not `T* const*`, which is an array that goes in)
    static constexpr bool typed_out = [] {
        if constexpr (std::is_pointer_v<Plain>) {
            using Pointee = std::remove_pointer_t<Plain>;
            if constexpr (std::is_pointer_v<Pointee> && !std::is_const_v<Pointee>)
                return IsCom<std::remove_cv_t<std::remove_pointer_t<Pointee>>>;
            else
                return false;
        } else {
            return false;
        }
    }();
};

// What `ArgRole` says of `T**`: T's iid (null for anything else).
template <class A>
constexpr const Guid* typed_out_iid() {
    using Plain = std::remove_cv_t<std::remove_reference_t<A>>;
    if constexpr (ArgRole<A, void>::typed_out) {
        return &InterfaceTraits<std::remove_cv_t<std::remove_pointer_t<std::remove_pointer_t<Plain>>>>::iid;
    } else {
        return nullptr;
    }
}

template <class PMF, size_t... K>
constexpr SlotSpec spec_build(std::index_sequence<K...>) {
    SlotSpec s;
    using Tr = MethodTraits<PMF>;
    using Args = typename Tr::Args;
    s.hidden_return = ::gta6rt::frame::HiddenReturn<typename Tr::Ret>::value;
    ((s.in_objects |= ArgRole<std::tuple_element_t<K, Args>, typename ::gta6rt::frame::PrevArg<K, Args>::type>::object
                          ? (1u << K)
                          : 0u),
     ...);
    // A method has at most one out-object parameter in the interfaces served here; the last one found wins.
    ((ArgRole<std::tuple_element_t<K, Args>, typename ::gta6rt::frame::PrevArg<K, Args>::type>::riid_out
          ? (void)(s.out_arg = static_cast<uint8_t>(K), s.out_by_riid = true)
          : (ArgRole<std::tuple_element_t<K, Args>, typename ::gta6rt::frame::PrevArg<K, Args>::type>::typed_out
                 ? (void)(s.out_arg = static_cast<uint8_t>(K), s.out_by_riid = false,
                          s.out_iid = typed_out_iid<std::tuple_element_t<K, Args>>())
                 : (void)0)),
     ...);
    return s;
}

// The spec of a method given by its pointer-to-member type (a method with no adapter has the empty spec). `Leaf` only makes the
// call dependent: the generated tables name interfaces before they define them (`ID3DBlob**` in a method of an earlier
// interface), and a spec is read from the interface's own traits, so it must be built when `slots<Leaf>` is instantiated.
template <class PMF, class Leaf>
constexpr SlotSpec spec_of_type() {
    if constexpr (MethodTraits<PMF>::adaptable && MethodTraits<PMF>::kCount <= 32) {
        return spec_build<PMF>(std::make_index_sequence<MethodTraits<PMF>::kCount>{});
    } else {
        return SlotSpec{};
    }
}

// A method of the RetVal form, `T* GetDesc(T* RetVal)`: the generated tables use it for every method that returns a struct, so the
// result buffer is the method's first argument and the method answers that same pointer.
template <class Ret, class Args, bool = (std::tuple_size_v<Args> >= 1)>
struct IsRetValForm : std::false_type {};
template <class Ret, class Args>
struct IsRetValForm<Ret, Args, true>
    : std::bool_constant<std::is_pointer_v<Ret> && !std::is_void_v<std::remove_pointer_t<Ret>> &&
                         !IsCom<std::remove_cv_t<std::remove_pointer_t<Ret>>> && std::is_same_v<std::tuple_element_t<0, Args>, Ret>> {};

// True for a guest pointer that is one of this layer's proxies or one a hand-built layer can name; no complaint is logged for anything
// else (unwrap() logs one), because the caller is asking which of two words is the object.
inline bool is_object_word(uint64_t guest) {
    if (!guest) return false;
    Registry& reg = Registry::get();
    if (reg.lookup(reinterpret_cast<const void*>(static_cast<uintptr_t>(guest)))) return true;
    return reg.resolve_foreign(guest) != nullptr;
}

// The holder of the argument in slot `index`, which is argument `k` of the method. An interface pointer the caller has taken back to the
// host object is used as it is (KnownCall::host_words); every other holder reads the frame by itself.
template <class Holder>
Holder make_holder(const gta6rt_guest_frame* f, unsigned index, unsigned k, uint32_t host_words) {
    if constexpr (std::is_constructible_v<Holder, const gta6rt_guest_frame*, unsigned, bool>)
        return Holder(f, index, k < 32 && ((host_words >> k) & 1u) != 0);
    else
        return Holder(f, index);
}

template <class Leaf, auto PMF, size_t... K>
void method_invoke(gta6rt_guest_frame* f, const KnownCall* known, std::index_sequence<K...>) {
    using Tr = MethodTraits<decltype(PMF)>;
    using Ret = typename Tr::Ret;
    using Args = typename Tr::Args;
    // A large struct comes back through a hidden pointer. For a member function the Win64 ABI passes `this` first and
    // the result address second (rcx = this, rdx = result), which is the `T* GetDesc(T* RetVal)` form of the headers.
    constexpr bool kHidden = ::gta6rt::frame::HiddenReturn<Ret>::value;
    constexpr unsigned kBase = kHidden ? 2u : 1u;
    if constexpr (IsRetValForm<Ret, Args>::value) {
        // The title is called in the other order too: the retail title was measured calling the device's GetCustomHeapProperties with the
        // result buffer in RCX and the device in RDX (the console's C convention; d3d12_xs_device.h, slot 26), and a method of another
        // object that returns a struct is called the same way by the same compiler. Only the first two words differ (the rest of the
        // arguments follow in R8, R9 and the stack either way), so whichever of the two is one of our proxies is `this`.
        if (!(known && known->self) && !is_object_word(f->rcx) && is_object_word(f->rdx)) std::swap(f->rcx, f->rdx);
    }
    Leaf* self = known && known->self ? static_cast<Leaf*>(known->self) : unwrap<Leaf>(f->rcx);
    const uint32_t host_words = known ? known->host_words : 0;
    if (!self) {
        // `this` is not one of our proxies: fail the way COM does for a bad pointer instead of crashing the host.
        ::gta6rt::frame::frame_return<uint64_t>(f, (std::is_same_v<Ret, void> || kHidden) ? 0 : static_cast<uint32_t>(kEPointer));
        return;
    }
    std::tuple<::gta6rt::frame::ArgHolder<std::tuple_element_t<K, Args>, typename ::gta6rt::frame::PrevArg<K, Args>::type>...>
        holders{make_holder<::gta6rt::frame::ArgHolder<std::tuple_element_t<K, Args>, typename ::gta6rt::frame::PrevArg<K, Args>::type>>(
            f, static_cast<unsigned>(K) + kBase, static_cast<unsigned>(K), host_words)...};
    (void)host_words;
    if constexpr (std::is_same_v<Ret, void>) {
        (self->*PMF)(std::get<K>(holders).get()...);
        (std::get<K>(holders).finish(), ...);
    } else if constexpr (kHidden) {
        static_assert(std::is_trivially_copyable_v<Ret>);
        Ret r = (self->*PMF)(std::get<K>(holders).get()...);
        (std::get<K>(holders).finish(), ...);
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(f->rdx)), &r, sizeof(Ret));
        f->rax = f->rdx;
        f->ret_is_float = 0;
    } else if constexpr (std::is_pointer_v<Ret> && IsCom<std::remove_cv_t<std::remove_pointer_t<Ret>>>) {
        // A borrowed interface pointer (no AddRef): the proxy takes its own reference.
        Ret r = (self->*PMF)(std::get<K>(holders).get()...);
        (std::get<K>(holders).finish(), ...);
        ::gta6rt::frame::frame_return<const void*>(f, wrap<std::remove_cv_t<std::remove_pointer_t<Ret>>>(r, false));
    } else {
        Ret r = (self->*PMF)(std::get<K>(holders).get()...);
        (std::get<K>(holders).finish(), ...);
        ::gta6rt::frame::frame_return<Ret>(f, r);
    }
}

template <class Leaf, auto PMF>
void method_handler(gta6rt_guest_frame* f, void* known) {
    static_assert(MethodTraits<decltype(PMF)>::adaptable, "no adapter for this COM method type");
    method_invoke<Leaf, PMF>(f, static_cast<const KnownCall*>(known), std::make_index_sequence<MethodTraits<decltype(PMF)>::kCount>{});
}

// A slot whose arguments need a translation this layer does not have yet: the guest gets E_NOTIMPL (or 0) and the first
// call of each such slot is logged by name, so it is visible rather than a silent wrong answer.
template <class Ret, class Tag>
void stub_handler(gta6rt_guest_frame* f, void*) {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true))
        std::fprintf(stderr, "[rt] com: %s has no argument translator on this host: returning E_NOTIMPL\n", Tag::name());
    if constexpr (std::is_void_v<Ret>) {
        f->rax = 0;
    } else if constexpr (sizeof(Ret) == 4 && std::is_integral_v<Ret>) {
        f->rax = 0x80004001u;  // E_NOTIMPL
    } else {
        f->rax = 0;
    }
    f->ret_is_float = 0;
}

template <class Pmf>
struct PmfRet;
template <class R, class C, class... A>
struct PmfRet<R (C::*)(A...)> {
    using type = R;
};
template <class R, class C, class... A>
struct PmfRet<R (C::*)(A...) const> {
    using type = R;
};
#if defined(__x86_64__)
template <class R, class C, class... A>
struct PmfRet<R (__attribute__((ms_abi)) C::*)(A...)> {
    using type = R;
};
#endif

}  // namespace gta6rt::com

// Pushes the slot of `Class::Name` (a method of the interface `Class`, called through the proxy of `Leaf`). `Sig` is the
// method's pointer-to-member type, which also selects among overloads.
// Same for a method that has no translator for one of its argument types.
#define GTA6RT_COM_SLOT_STUB(out, Leaf, Class, Name, Sig)                                                   \
    do {                                                                                                     \
        struct SlotTag {                                                                                     \
            static const char* name() { return #Class "::" #Name; }                                          \
        };                                                                                                   \
        (out).push_back({&::gta6rt::com::stub_handler<typename ::gta6rt::com::PmfRet<Sig>::type, SlotTag>,   \
                         #Class "::" #Name, ::gta6rt::com::spec_of_type<Sig, Leaf>()});                      \
    } while (0)

#define GTA6RT_COM_SLOT(out, Leaf, Class, Name, Sig)                                                         \
    (out).push_back({&::gta6rt::com::method_handler<Leaf, static_cast<Sig>(&Class::Name)>, #Class "::" #Name, \
                     ::gta6rt::com::spec_of_type<Sig, Leaf>()})

namespace gta6rt::com {

// The slots of interface `I` in table order (the base chain first), as the proxy of `I` serves them.
template <class I>
const SlotList& slots_of() {
    static const SlotList list = [] {
        SlotList l;
        InterfaceTraits<I>::template slots<I>(l);
        return l;
    }();
    return list;
}

// Runs the typed handler of `slot` on a copy of `f` in which `this` is `proxy` (a proxy this layer made) and answers its result
// word. It is how a call that arrived through another object's table, with the registers the guest passed, reaches these
// translators: interface-pointer arguments become host objects, structs with pointers inside are rebuilt, out-parameters come
// back as proxies. `f` itself is left as it was. The answer is the integer register: no COM method here returns a float.
// `known`: what the caller found out about the call before (KnownCall).
inline uint64_t forward_frame(const SlotInfo& slot, const gta6rt_guest_frame& f, const void* proxy, KnownCall known = {}) {
    gta6rt_guest_frame g = f;
    g.rcx = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(proxy));
    slot.frame(&g, &known);
    return g.rax;
}

}  // namespace gta6rt::com

// ---- How the proxies cross the frame adapter -----------------------------------------------------------------------

namespace gta6rt::frame {

// `T*` with T an interface: the guest's proxy becomes the host object.
template <class T, class Prev>
struct ArgCodec<T*, Prev, std::enable_if_t<com::IsCom<std::remove_cv_t<T>>>> {
    static constexpr bool kCustom = true;
    struct Holder {
        T* value;
        // `host`: the word is the host object already (com::KnownCall)
        Holder(const gta6rt_guest_frame* f, unsigned index, bool host = false)
            : value(host ? reinterpret_cast<T*>(static_cast<uintptr_t>(int_slot(f, index)))
                         : com::unwrap<std::remove_cv_t<T>>(int_slot(f, index))) {}
        T* get() { return value; }
        void finish() {}
    };
};

// `T**` with T an interface (an out-parameter): the host writes a temporary, the guest's slot gets the proxy.
template <class T, class Prev>
struct ArgCodec<T**, Prev, std::enable_if_t<com::IsCom<T>>> {
    static constexpr bool kCustom = true;
    struct Holder {
        T* tmp = nullptr;
        T** guest_slot;
        Holder(const gta6rt_guest_frame* f, unsigned index)
            : guest_slot(reinterpret_cast<T**>(static_cast<uintptr_t>(int_slot(f, index)))) {}
        T** get() { return guest_slot ? &tmp : nullptr; }
        void finish() {
            if (guest_slot) *reinterpret_cast<uintptr_t*>(guest_slot) = reinterpret_cast<uintptr_t>(com::wrap<T>(tmp, true));
        }
    };
};

// `T* const* pp` with T an interface and the element count in the previous parameter (`UINT NumCommandLists,
// ID3D12CommandList* const* ppCommandLists`): every guest proxy in the array becomes its host object.
template <class T, class Prev>
struct ArgCodec<T* const*, Prev, std::enable_if_t<com::IsCom<T> && std::is_integral_v<Prev>>> {
    static constexpr bool kCustom = true;
    struct Holder {
        std::vector<T*> items;
        bool present;
        Holder(const gta6rt_guest_frame* f, unsigned index) {
            const uintptr_t arr = static_cast<uintptr_t>(int_slot(f, index));
            present = arr != 0;
            const uint32_t count = index > 0 ? static_cast<uint32_t>(int_slot(f, index - 1)) : 0u;
            if (!present) return;
            items.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                uint64_t g;
                std::memcpy(&g, reinterpret_cast<const void*>(arr + 8ull * i), 8);
                items.push_back(com::unwrap<T>(g));
            }
        }
        T* const* get() { return present ? items.data() : nullptr; }
        void finish() {}
    };
};

// `REFIID riid, void** ppv`: the interface is named by the riid in the previous parameter.
template <class Prev>
struct ArgCodec<void**, Prev,
                std::enable_if_t<std::is_same_v<std::remove_cv_t<std::remove_reference_t<Prev>>, GTA6RT_COM_GUID_TYPE>>> {
    static constexpr bool kCustom = true;
    struct Holder {
        void* tmp = nullptr;
        void** guest_slot;
        com::Guid riid{};
        Holder(const gta6rt_guest_frame* f, unsigned index)
            : guest_slot(reinterpret_cast<void**>(static_cast<uintptr_t>(int_slot(f, index)))) {
            const uint64_t p = index > 0 ? int_slot(f, index - 1) : 0;
            if (p) riid = com::guid_from(reinterpret_cast<const void*>(static_cast<uintptr_t>(p)));
        }
        void** get() { return guest_slot ? &tmp : nullptr; }
        void finish() {
            if (!guest_slot) return;
            // Null stays null; an interface the proxy layer has no table for is released, never handed over as a host pointer.
            *guest_slot = tmp;
            com::publish_object(guest_slot, riid);
        }
    };
};

}  // namespace gta6rt::frame
