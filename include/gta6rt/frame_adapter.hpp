#pragma once

/*
 * Win64 <-> host adapters for the arm64 (FEXCore) backend, header-only C++17.
 *
 * On x86_64 the guest and the host share one calling convention (ms_abi) and call each other directly. On arm64 the
 * guest is translated x86-64 code, so every call that crosses the boundary goes through a register frame:
 *
 *   guest -> host   frame_handler<&fn>  reads the Win64 arguments from a gta6rt_guest_frame and calls the typed host
 *                   function `fn`; frame_of<&fn>() is the same or nullptr when `fn` cannot be adapted (C varargs).
 *   host -> guest   guest::call<R>(address, args...) and guest::Fn<R(A...)> pass the arguments to
 *                   gta6rt_isa_call_guest by the Win64 rules.
 *
 * Win64 rules implemented here (position based: argument i is rcx/rdx/r8/r9 or xmm0..xmm3, then the stack at
 * rsp+0x28+8*(i-4); the caller owns 32 bytes of shadow space):
 *   - integers, enums, bool, pointers and references: integer slot (a reference is a pointer);
 *   - float and double: the xmm slot of the same position (low 32 / 64 bits);
 *   - an aggregate of 1, 2, 4 or 8 bytes: the integer slot, by value; any other size: a pointer to a caller copy;
 *   - return: integers and pointers in rax, float/double in xmm0, an aggregate of 1/2/4/8 bytes in rax, any other
 *     aggregate through a hidden first argument (rcx = result address, which is also returned in rax), which shifts
 *     the visible arguments by one.
 * Not adaptable: C variadic functions (frame_of returns nullptr), long double, 16-byte vectors.
 */

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <type_traits>
#include <utility>

#include <gta6rt/isa.h>

namespace gta6rt::frame {

inline constexpr uint64_t kStackArgsOffset = 0x28;

template <class T, bool = std::is_class_v<T> || std::is_union_v<T>>
struct IsAggregate : std::false_type {};
template <class T>
struct IsAggregate<T, true> : std::true_type {};

// An aggregate that travels in one integer register: 1, 2, 4 or 8 bytes.
template <class T, bool = IsAggregate<T>::value>
struct InRegister : std::false_type {};
template <class T>
struct InRegister<T, true> : std::bool_constant<sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8> {};

// A return value that goes through the hidden first argument.
template <class R, bool = IsAggregate<R>::value>
struct HiddenReturn : std::false_type {};
template <class R>
struct HiddenReturn<R, true> : std::bool_constant<!InRegister<R>::value> {};

inline uint64_t stack_slot(const gta6rt_guest_frame* f, unsigned index) {
    uint64_t v;
    std::memcpy(&v, reinterpret_cast<const void*>(static_cast<uintptr_t>(f->rsp + kStackArgsOffset + 8ull * (index - 4))), 8);
    return v;
}

inline uint64_t int_slot(const gta6rt_guest_frame* f, unsigned index) {
    switch (index) {
    case 0: return f->rcx;
    case 1: return f->rdx;
    case 2: return f->r8;
    case 3: return f->r9;
    default: return stack_slot(f, index);
    }
}

inline uint64_t float_slot(const gta6rt_guest_frame* f, unsigned index) {
    switch (index) {
    case 0: return f->xmm0;
    case 1: return f->xmm1;
    case 2: return f->xmm2;
    case 3: return f->xmm3;
    default: return stack_slot(f, index);
    }
}

template <class T>
T frame_arg(const gta6rt_guest_frame* f, unsigned index) {
    if constexpr (std::is_reference_v<T>) {
        using U = std::remove_reference_t<T>;
        return static_cast<T>(*reinterpret_cast<U*>(static_cast<uintptr_t>(int_slot(f, index))));
    } else if constexpr (std::is_same_v<T, float>) {
        const uint32_t bits = static_cast<uint32_t>(float_slot(f, index));
        float v;
        std::memcpy(&v, &bits, 4);
        return v;
    } else if constexpr (std::is_same_v<T, double>) {
        const uint64_t bits = float_slot(f, index);
        double v;
        std::memcpy(&v, &bits, 8);
        return v;
    } else if constexpr (std::is_pointer_v<T>) {
        return reinterpret_cast<T>(static_cast<uintptr_t>(int_slot(f, index)));
    } else if constexpr (std::is_same_v<T, bool>) {
        return (int_slot(f, index) & 0xff) != 0;
    } else if constexpr (IsAggregate<T>::value) {
        static_assert(std::is_trivially_copyable_v<T>, "an aggregate argument must be trivially copyable");
        const uint64_t raw = int_slot(f, index);
        T v;
        if constexpr (InRegister<T>::value)
            std::memcpy(&v, &raw, sizeof(T));
        else
            std::memcpy(&v, reinterpret_cast<const void*>(static_cast<uintptr_t>(raw)), sizeof(T));
        return v;
    } else {
        static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>, "unsupported argument type");
        static_assert(sizeof(T) <= 8, "long double and 128-bit integers have no frame adapter");
        return static_cast<T>(int_slot(f, index));
    }
}

template <class R>
void frame_return(gta6rt_guest_frame* f, R v) {
    if constexpr (std::is_same_v<R, void>) {
    } else if constexpr (std::is_same_v<R, float>) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        f->xmm0_ret = bits;
        f->ret_is_float = 1;
    } else if constexpr (std::is_same_v<R, double>) {
        std::memcpy(&f->xmm0_ret, &v, 8);
        f->ret_is_float = 1;
    } else if constexpr (std::is_pointer_v<R>) {
        f->rax = reinterpret_cast<uintptr_t>(v);
        f->ret_is_float = 0;
    } else if constexpr (IsAggregate<R>::value) {
        static_assert(InRegister<R>::value, "a large aggregate is returned through the hidden pointer, see frame_invoke");
        static_assert(std::is_trivially_copyable_v<R>);
        uint64_t raw = 0;
        std::memcpy(&raw, &v, sizeof(R));
        f->rax = raw;
        f->ret_is_float = 0;
    } else if constexpr (std::is_same_v<R, bool>) {
        f->rax = v ? 1 : 0;
        f->ret_is_float = 0;
    } else if constexpr (std::is_enum_v<R>) {
        using U = std::underlying_type_t<R>;
        f->rax = std::is_signed_v<U> ? static_cast<uint64_t>(static_cast<int64_t>(v)) : static_cast<uint64_t>(v);
        f->ret_is_float = 0;
    } else if constexpr (std::is_signed_v<R>) {
        f->rax = static_cast<uint64_t>(static_cast<int64_t>(v));
        f->ret_is_float = 0;
    } else {
        f->rax = static_cast<uint64_t>(v);
        f->ret_is_float = 0;
    }
}

// Function type traits. `adaptable` is false for anything the template cannot express.
template <class Fn>
struct FrameTraits {
    static constexpr bool adaptable = false;
};

#define GTA6RT_FRAME_TRAITS(QUAL)                                         \
    template <class R, class... A>                                        \
    struct FrameTraits<R (*)(A...) QUAL> {                                \
        static constexpr bool adaptable = true;                           \
        using Ret = R;                                                    \
        using Args = std::tuple<A...>;                                    \
        static constexpr size_t kCount = sizeof...(A);                    \
    };
GTA6RT_FRAME_TRAITS()
GTA6RT_FRAME_TRAITS(noexcept)
#if defined(__x86_64__)
#define GTA6RT_FRAME_TRAITS_MS(QUAL)                                      \
    template <class R, class... A>                                        \
    struct FrameTraits<R(__attribute__((ms_abi)) *)(A...) QUAL> {         \
        static constexpr bool adaptable = true;                           \
        using Ret = R;                                                    \
        using Args = std::tuple<A...>;                                    \
        static constexpr size_t kCount = sizeof...(A);                    \
    };
GTA6RT_FRAME_TRAITS_MS()
GTA6RT_FRAME_TRAITS_MS(noexcept)
#undef GTA6RT_FRAME_TRAITS_MS
#endif
#undef GTA6RT_FRAME_TRAITS

// ---- Argument holders -------------------------------------------------------------------------------------------
// A parameter normally is the value frame_arg reads from its slot. A type whose guest form needs more than a bit copy
// (a COM interface pointer is a proxy the guest holds, an interface out-parameter has to be wrapped after the call)
// specialises ArgCodec<T, Prev>: `kCustom = true` and a `Holder` that is built from (frame, index), hands the host
// function its argument with get(), and runs finish() after the call returns. `Prev` is the type of the parameter just
// before this one (void for the first), which is how a `void**` that follows a REFIID is told from any other `void**`.
template <class T, class Prev = void, class = void>
struct ArgCodec {
    static constexpr bool kCustom = false;
};

template <class T>
struct DefaultHolder {
    T value;
    DefaultHolder(const gta6rt_guest_frame* f, unsigned index) : value(frame_arg<T>(f, index)) {}
    T get() { return static_cast<T>(value); }
    void finish() {}
};

template <class T, class Prev, bool = ArgCodec<T, Prev>::kCustom>
struct ArgHolder : DefaultHolder<T> {
    using DefaultHolder<T>::DefaultHolder;
};
template <class T, class Prev>
struct ArgHolder<T, Prev, true> : ArgCodec<T, Prev>::Holder {
    using ArgCodec<T, Prev>::Holder::Holder;
};

// The type of parameter I-1 of Args (void for I == 0).
template <size_t I, class Args>
struct PrevArg {
    using type = std::tuple_element_t<I - 1, Args>;
};
template <class Args>
struct PrevArg<0, Args> {
    using type = void;
};

template <auto F, size_t... I>
void frame_invoke(gta6rt_guest_frame* f, std::index_sequence<I...>) {
    using Tr = FrameTraits<decltype(F)>;
    using Ret = typename Tr::Ret;
    using Args = typename Tr::Args;
    constexpr unsigned kBase = HiddenReturn<Ret>::value ? 1u : 0u;
    std::tuple<ArgHolder<std::tuple_element_t<I, Args>, typename PrevArg<I, Args>::type>...> holders{
        ArgHolder<std::tuple_element_t<I, Args>, typename PrevArg<I, Args>::type>(f, static_cast<unsigned>(I) + kBase)...};
    if constexpr (std::is_same_v<Ret, void>) {
        F(std::get<I>(holders).get()...);
        (std::get<I>(holders).finish(), ...);
    } else if constexpr (HiddenReturn<Ret>::value) {
        static_assert(std::is_trivially_copyable_v<Ret>);
        Ret r = F(std::get<I>(holders).get()...);
        (std::get<I>(holders).finish(), ...);
        std::memcpy(reinterpret_cast<void*>(static_cast<uintptr_t>(f->rcx)), &r, sizeof(Ret));
        f->rax = f->rcx;
        f->ret_is_float = 0;
    } else {
        Ret r = F(std::get<I>(holders).get()...);
        (std::get<I>(holders).finish(), ...);
        frame_return<Ret>(f, r);
    }
}

template <auto F>
void frame_handler(gta6rt_guest_frame* f, void*) {
    static_assert(FrameTraits<decltype(F)>::adaptable, "no frame adapter for this function type (C varargs?)");
    frame_invoke<F>(f, std::make_index_sequence<FrameTraits<decltype(F)>::kCount>{});
}

// The adapter for F, or nullptr when F has none. Safe to use for tables that mix in varargs functions.
template <auto F>
constexpr gta6rt_frame_handler frame_of() {
    if constexpr (FrameTraits<decltype(F)>::adaptable)
        return &frame_handler<F>;
    else
        return nullptr;
}

// A guest-callable address for `native` (x86_64) or for the frame adapter (arm64). Created once per call site by
// the caller; returns 0 when the adapter is missing or the thunk cannot be made.
inline gta6rt_gva make_guest_address(const void* native, gta6rt_frame_handler frame, const char* debug_name) {
#if defined(__x86_64__) && !defined(GTA6RT_FRAME_FORCE_THUNKS)  // the tests force the arm64 path on x86_64 hosts
    (void)frame;
    (void)debug_name;
    return reinterpret_cast<gta6rt_gva>(native);
#else
    (void)native;
    if (!frame) return 0;
    gta6rt_thunk_desc d{};
    d.kind = GTA6RT_THUNK_FRAME;
    d.fn = reinterpret_cast<const void*>(frame);
    d.user = nullptr;
    d.debug_name = debug_name;
    gta6rt_gva out = 0;
    return gta6rt_isa_make_thunk(&d, &out) == GTA6RT_OK ? out : 0;
#endif
}

}  // namespace gta6rt::frame

namespace gta6rt::guest {

namespace detail {

template <class T>
inline void pack(gta6rt_guest_args& g, unsigned i, const T& v) {
    uint64_t raw = 0;
    if constexpr (std::is_same_v<T, float>) {
        uint32_t bits;
        std::memcpy(&bits, &v, 4);
        raw = bits;
        g.float_mask |= 1u << i;
    } else if constexpr (std::is_same_v<T, double>) {
        std::memcpy(&raw, &v, 8);
        g.float_mask |= 1u << i;
    } else if constexpr (std::is_pointer_v<T>) {
        raw = reinterpret_cast<uintptr_t>(v);
    } else if constexpr (std::is_same_v<T, bool>) {
        raw = v ? 1 : 0;
    } else if constexpr (frame::IsAggregate<T>::value) {
        static_assert(std::is_trivially_copyable_v<T>);
        if constexpr (frame::InRegister<T>::value)
            std::memcpy(&raw, &v, sizeof(T));
        else
            raw = reinterpret_cast<uintptr_t>(&v);  // Win64: a pointer to a copy; `v` outlives the call
    } else if constexpr (std::is_enum_v<T>) {
        using U = std::underlying_type_t<T>;
        raw = std::is_signed_v<U> ? static_cast<uint64_t>(static_cast<int64_t>(v)) : static_cast<uint64_t>(v);
    } else {
        static_assert(std::is_arithmetic_v<T> && sizeof(T) <= 8, "unsupported argument type");
        raw = std::is_signed_v<T> ? static_cast<uint64_t>(static_cast<int64_t>(v)) : static_cast<uint64_t>(v);
    }
    g.args[i] = raw;
}

template <class T>
inline void pack_one(gta6rt_guest_args& g, unsigned i, T&& v) {
    if constexpr (std::is_reference_v<T>) {
        // A reference parameter is a pointer in Win64.
        g.args[i] = reinterpret_cast<uintptr_t>(&v);
    } else {
        pack<std::remove_cv_t<std::remove_reference_t<T>>>(g, i, v);
    }
}

}  // namespace detail

// Calls the guest function at `target` with the Win64 convention. R and A... are the function's declared types:
// `call<bool, HRESULT, const char*, void*>(addr, hr, msg, ctx)`; Fn below wraps this for a callback type.
template <class R, class... A>
R call(gta6rt_gva target, A... args) {
    constexpr unsigned kHidden = frame::HiddenReturn<R>::value ? 1u : 0u;
    static_assert(sizeof...(A) + kHidden <= 16, "gta6rt_isa_call_guest takes at most 16 arguments");
    gta6rt_guest_args g{};
    gta6rt_guest_ret ret{};
    unsigned i = kHidden;
    (detail::pack_one<A>(g, i++, std::forward<A>(args)), ...);
    g.count = static_cast<uint32_t>(sizeof...(A)) + kHidden;
    if constexpr (std::is_void_v<R>) {
        gta6rt_isa_call_guest(target, &g, &ret);
    } else if constexpr (frame::HiddenReturn<R>::value) {
        static_assert(std::is_trivially_copyable_v<R>);
        alignas(R) unsigned char storage[sizeof(R)];
        g.args[0] = reinterpret_cast<uintptr_t>(storage);
        gta6rt_isa_call_guest(target, &g, &ret);
        R v;
        std::memcpy(&v, storage, sizeof(R));
        return v;
    } else {
        gta6rt_isa_call_guest(target, &g, &ret);
        if constexpr (std::is_same_v<R, float>) {
            const uint32_t bits = static_cast<uint32_t>(ret.xmm0_lo);
            float v;
            std::memcpy(&v, &bits, 4);
            return v;
        } else if constexpr (std::is_same_v<R, double>) {
            double v;
            std::memcpy(&v, &ret.xmm0_lo, 8);
            return v;
        } else if constexpr (std::is_pointer_v<R>) {
            return reinterpret_cast<R>(static_cast<uintptr_t>(ret.rax));
        } else if constexpr (std::is_same_v<R, bool>) {
            return (ret.rax & 0xff) != 0;
        } else if constexpr (frame::IsAggregate<R>::value) {
            static_assert(std::is_trivially_copyable_v<R>);
            R v;
            std::memcpy(&v, &ret.rax, sizeof(R));
            return v;
        } else {
            return static_cast<R>(ret.rax);
        }
    }
}

template <class Sig>
class Fn;

// A guest function pointer of signature R(A...): one 8-byte trivially copyable value, so it can be a parameter,
// a struct member or a frame-adapted argument like the raw pointer it replaces. operator() calls through the ISA.
template <class R, class... A>
class Fn<R(A...)> {
public:
    Fn() = default;
    Fn(std::nullptr_t) {}
    explicit Fn(gta6rt_gva address) : address_(address) {}
    R operator()(A... args) const { return call<R, A...>(address_, std::forward<A>(args)...); }
    explicit operator bool() const { return address_ != 0; }
    gta6rt_gva address() const { return address_; }
    friend bool operator==(Fn a, Fn b) { return a.address_ == b.address_; }
    friend bool operator!=(Fn a, Fn b) { return a.address_ != b.address_; }
    friend bool operator==(Fn a, std::nullptr_t) { return a.address_ == 0; }
    friend bool operator!=(Fn a, std::nullptr_t) { return a.address_ != 0; }

private:
    gta6rt_gva address_ = 0;
};

// Calls a function pointer that the title handed to the host. On x86_64 that is a plain (ms_abi) call. On arm64 the
// pointer is either a host function (the host registering its own callback through the same API: called directly) or
// guest code (inside a range registered with gta6rt_isa_register_guest_code: entered through the ISA by the Win64
// rules). `A...` come from the pointer's type; the arguments convert to them as in an ordinary call.
#if defined(__aarch64__) || defined(GTA6RT_GUEST_INVOKE_TEST)
namespace detail {
template <class T>
struct Identity {
    using type = T;
};
}  // namespace detail

template <class R, class... A>
R invoke(R (*fn)(A...), typename detail::Identity<A>::type... args) {
    const gta6rt_gva address = static_cast<gta6rt_gva>(reinterpret_cast<uintptr_t>(fn));
    if (fn != nullptr && gta6rt_isa_is_guest_code(address) != 0)
        return call<R, A...>(address, std::forward<typename detail::Identity<A>::type>(args)...);
    return fn(std::forward<typename detail::Identity<A>::type>(args)...);
}
#else
template <class F, class... A>
decltype(auto) invoke(F fn, A&&... args) {
    return fn(std::forward<A>(args)...);
}
#endif

}  // namespace gta6rt::guest
