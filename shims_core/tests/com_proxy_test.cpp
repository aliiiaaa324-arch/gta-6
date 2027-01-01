// Host-only test of include/gta6rt/com_proxy.hpp with fake COM objects: proxies, slot handlers called with fabricated
// Win64 frames, interface pointers in arguments and out-parameters, reference counting, QueryInterface. No guest runs.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>

// Host-only: the thunk of a frame handler is the handler itself (no guest runs), which also forces the arm64 code path of
// slot_address on x86_64 hosts.
#define GTA6RT_FRAME_FORCE_THUNKS 1

struct GUID {
    uint32_t Data1;
    uint16_t Data2, Data3;
    uint8_t Data4[8];
};
using REFIID = const GUID&;
struct IUnknown {
    virtual int32_t QueryInterface(REFIID, void**) = 0;
    virtual uint32_t AddRef() = 0;
    virtual uint32_t Release() = 0;
};

#include <gta6rt/com_proxy.hpp>

extern "C" gta6rt_status gta6rt_isa_make_thunk(const gta6rt_thunk_desc* desc, gta6rt_gva* out) {
    *out = reinterpret_cast<gta6rt_gva>(desc->fn);
    return GTA6RT_OK;
}

namespace {

int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            ++g_failed;                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);                  \
        }                                                                     \
    } while (0)

struct IBaz : IUnknown {
    virtual int Ping(int x) = 0;
    struct Desc { uint64_t a, b, c; };          // 24 bytes: returned through a hidden pointer
    struct Handle { uint64_t ptr; };            // 8 bytes: returned in rax
    virtual Desc GetDesc() = 0;
    virtual Handle GetHandle(int bias) = 0;
    virtual Desc Describe(int x, float f) = 0;  // hidden pointer plus real arguments
};
struct IFoo : IUnknown {
    virtual int32_t Take(int a, IBaz* baz) = 0;
    virtual int32_t MakeBaz(IBaz** out) = 0;
    virtual int32_t MakeAny(REFIID riid, void** out) = 0;
    virtual void Tick(float f, double d) = 0;
    virtual IBaz* Borrow() = 0;
};
struct IFoo2 : IFoo {
    virtual int32_t Extra(int a) = 0;
};

constexpr GUID kBazId = {0xb0000001, 1, 2, {1, 2, 3, 4, 5, 6, 7, 8}};
constexpr GUID kFooId = {0xf0000001, 1, 2, {1, 2, 3, 4, 5, 6, 7, 9}};
constexpr GUID kFoo2Id = {0xf0000002, 1, 2, {1, 2, 3, 4, 5, 6, 7, 10}};
constexpr GUID kUnknownId = {0xdead0001, 1, 2, {9, 9, 9, 9, 9, 9, 9, 9}};
bool same(const GUID& a, const GUID& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

int g_live_objects = 0;

struct BazImpl final : IBaz {
    uint32_t refs = 1;
    BazImpl() { ++g_live_objects; }
    int32_t QueryInterface(REFIID id, void** out) override {
        if (same(id, kBazId)) { *out = static_cast<IBaz*>(this); ++refs; return 0; }
        *out = nullptr;
        return static_cast<int32_t>(0x80004002u);
    }
    uint32_t AddRef() override { return ++refs; }
    uint32_t Release() override { const uint32_t r = --refs; if (!r) { --g_live_objects; delete this; } return r; }
    int Ping(int x) override { return x * 2; }
    Desc GetDesc() override { return {1, 2, 3}; }
    Handle GetHandle(int bias) override { return {0x1000u + static_cast<uint64_t>(bias)}; }
    Desc Describe(int x, float f) override { return {static_cast<uint64_t>(x), static_cast<uint64_t>(f * 10), 99}; }
};

// One object that is both an IFoo2 and an IBaz: unwrap/QueryInterface must move between the two.
struct Combo final : IFoo2, IBaz {
    uint32_t refs = 1;
    BazImpl* last_baz = nullptr;
    IBaz* seen_baz = nullptr;
    int seen_a = 0;
    float seen_f = 0;
    double seen_d = 0;
    BazImpl* borrowed = nullptr;
    Combo() { ++g_live_objects; }
    int32_t QueryInterface(REFIID id, void** out) override {
        *out = nullptr;
        if (same(id, kFoo2Id)) *out = static_cast<IFoo2*>(this);
        else if (same(id, kFooId)) *out = static_cast<IFoo*>(this);
        else if (same(id, kBazId)) *out = static_cast<IBaz*>(this);
        if (!*out) return static_cast<int32_t>(0x80004002u);
        ++refs;
        return 0;
    }
    uint32_t AddRef() override { return ++refs; }
    uint32_t Release() override { const uint32_t r = --refs; if (!r) { --g_live_objects; delete this; } return r; }
    int32_t Take(int a, IBaz* baz) override { seen_a = a; seen_baz = baz; return 11; }
    int32_t MakeBaz(IBaz** out) override { last_baz = new BazImpl; *out = last_baz; return 0; }
    int32_t MakeAny(REFIID riid, void** out) override {
        *out = nullptr;
        if (same(riid, kBazId)) { last_baz = new BazImpl; *out = static_cast<IBaz*>(last_baz); return 0; }
        return static_cast<int32_t>(0x80004002u);
    }
    void Tick(float f, double d) override { seen_f = f; seen_d = d; }
    IBaz* Borrow() override { if (!borrowed) borrowed = new BazImpl; return borrowed; }
    int32_t Extra(int a) override { return a + 1000; }
    int Ping(int x) override { return x + 1; }
    Desc GetDesc() override { return {7, 8, 9}; }
    Handle GetHandle(int bias) override { return {0x2000u + static_cast<uint64_t>(bias)}; }
    Desc Describe(int x, float f) override { return {static_cast<uint64_t>(x) + 1, 0, static_cast<uint64_t>(f)}; }
};

}  // namespace

namespace gta6rt::com {
using namespace ::gta6rt::com;
template <>
struct InterfaceTraits<IBaz> {
    static constexpr Guid iid = make_guid(0xb0000001, 1, 2, 1, 2, 3, 4, 5, 6, 7, 8);
    static constexpr const char* name = "IBaz";
    template <class Leaf>
    static void slots(SlotList& out) {
        InterfaceTraits<::IUnknown>::slots<Leaf>(out);
        GTA6RT_COM_SLOT(out, Leaf, IBaz, Ping, int (IBaz::*)(int));
        GTA6RT_COM_SLOT(out, Leaf, IBaz, GetDesc, IBaz::Desc (IBaz::*)());
        GTA6RT_COM_SLOT(out, Leaf, IBaz, GetHandle, IBaz::Handle (IBaz::*)(int));
        GTA6RT_COM_SLOT(out, Leaf, IBaz, Describe, IBaz::Desc (IBaz::*)(int, float));
    }
};
template <>
struct InterfaceTraits<IFoo> {
    static constexpr Guid iid = make_guid(0xf0000001, 1, 2, 1, 2, 3, 4, 5, 6, 7, 9);
    static constexpr const char* name = "IFoo";
    template <class Leaf>
    static void slots(SlotList& out) {
        InterfaceTraits<::IUnknown>::slots<Leaf>(out);
        GTA6RT_COM_SLOT(out, Leaf, IFoo, Take, int32_t (IFoo::*)(int, IBaz*));
        GTA6RT_COM_SLOT(out, Leaf, IFoo, MakeBaz, int32_t (IFoo::*)(IBaz**));
        GTA6RT_COM_SLOT(out, Leaf, IFoo, MakeAny, int32_t (IFoo::*)(REFIID, void**));
        GTA6RT_COM_SLOT(out, Leaf, IFoo, Tick, void (IFoo::*)(float, double));
        GTA6RT_COM_SLOT(out, Leaf, IFoo, Borrow, IBaz* (IFoo::*)());
    }
};
template <>
struct InterfaceTraits<IFoo2> {
    static constexpr Guid iid = make_guid(0xf0000002, 1, 2, 1, 2, 3, 4, 5, 6, 7, 10);
    static constexpr const char* name = "IFoo2";
    template <class Leaf>
    static void slots(SlotList& out) {
        InterfaceTraits<IFoo>::slots<Leaf>(out);
        GTA6RT_COM_SLOT(out, Leaf, IFoo2, Extra, int32_t (IFoo2::*)(int));
    }
};
}  // namespace gta6rt::com

namespace {

using namespace gta6rt::com;

constexpr unsigned kQI = 0, kAddRef = 1, kRelease = 2, kFooTake = 3, kFooMakeBaz = 4, kFooMakeAny = 5, kFooTick = 6,
                   kFooBorrow = 7, kFoo2Extra = 8, kBazPing = 3, kBazGetDesc = 4, kBazGetHandle = 5, kBazDescribe = 6;

gta6rt_guest_frame call_slot(const void* proxy, unsigned slot, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0) {
    const auto* p = static_cast<const Proxy*>(proxy);
    gta6rt_guest_frame f{};
    f.rcx = reinterpret_cast<uint64_t>(proxy);
    f.rdx = a1;
    f.r8 = a2;
    f.r9 = a3;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(p->vtable[slot]))(&f, nullptr);
    return f;
}
uint64_t u(const void* p) { return reinterpret_cast<uint64_t>(p); }

void test_wrap_and_methods() {
    Combo* c = new Combo;  // refs = 1, handed over
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    CHECK(foo != nullptr);
    CHECK(Registry::get().live_count() == 1);
    CHECK(wrap<IFoo2>(static_cast<IFoo2*>(c), false) == foo);  // same pointer, same proxy
    CHECK(c->refs == 1);                                        // the lent pointer did not add a host reference
    CHECK(call_slot(foo, kRelease).rax == 1);                   // drop the second guest reference
    CHECK(static_cast<const Proxy*>(foo)->vtable[kFoo2Extra] != nullptr);

    CHECK(call_slot(foo, kFoo2Extra, 5).rax == 1005);           // an inherited-interface slot past IFoo's
    CHECK(call_slot(foo, kFooTake, 7, 0).rax == 11);            // null interface argument
    CHECK(c->seen_a == 7 && c->seen_baz == nullptr);

    BazImpl* b = new BazImpl;
    const void* baz = wrap<IBaz>(b, true);
    CHECK(call_slot(baz, kBazPing, 21).rax == 42);
    CHECK(call_slot(foo, kFooTake, 9, u(baz)).rax == 11);       // the proxy becomes the host object
    CHECK(c->seen_a == 9 && c->seen_baz == b);

    gta6rt_guest_frame f{};
    float fl = 1.5f;
    double db = 2.25;
    uint32_t fbits;
    std::memcpy(&fbits, &fl, 4);
    uint64_t dbits;
    std::memcpy(&dbits, &db, 8);
    f.rcx = u(foo);
    f.xmm1 = fbits;
    f.xmm2 = dbits;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(foo)->vtable[kFooTick]))(&f, nullptr);
    CHECK(c->seen_f == 1.5f && c->seen_d == 2.25);

    CHECK(call_slot(baz, kRelease).rax == 0);                   // last guest reference: the host object goes away
    CHECK(g_live_objects == 1);                                 // only the combo is left
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
    CHECK(Registry::get().live_count() == 0);
}

void test_out_params() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);

    uint64_t slot = 0xdeadbeef;
    CHECK(call_slot(foo, kFooMakeBaz, u(&slot)).rax == 0);
    const Proxy* baz = reinterpret_cast<const Proxy*>(slot);
    CHECK(Registry::get().lookup(baz) != nullptr);              // the guest got a proxy, not the host pointer
    CHECK(slot != reinterpret_cast<uint64_t>(static_cast<IBaz*>(c->last_baz)));
    CHECK(call_slot(baz, kBazPing, 4).rax == 8);                // and can call through it
    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(g_live_objects == 1);

    // REFIID + void**
    slot = 0xdeadbeef;
    CHECK(call_slot(foo, kFooMakeAny, u(&kBazId), u(&slot)).rax == 0);
    baz = reinterpret_cast<const Proxy*>(slot);
    CHECK(Registry::get().lookup(baz) != nullptr);
    CHECK(call_slot(baz, kBazPing, 3).rax == 6);
    CHECK(call_slot(baz, kRelease).rax == 0);

    // an interface the host cannot make: the out pointer is null and nothing leaks
    slot = 0xdeadbeef;
    CHECK(static_cast<int32_t>(call_slot(foo, kFooMakeAny, u(&kUnknownId), u(&slot)).rax) < 0);
    CHECK(slot == 0);
    CHECK(g_live_objects == 1);

    CHECK(call_slot(foo, kRelease).rax == 0);
}

// The host makes an interface the proxy layer has no table for: the guest gets null and the host's reference is released.
void test_unregistered_out() {
    struct ILonely : IUnknown {};  // never registered
    (void)sizeof(ILonely);
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    // MakeAny(kBazId) works only because IBaz is registered (desc_of<IBaz> ran in the test above); unregister is
    // represented by an IID nobody registered, covered in test_out_params. Here: IBaz must be found by IID.
    CHECK(Registry::get().find(InterfaceTraits<IBaz>::iid) != nullptr);
    CHECK(Registry::get().find(guid_from(&kUnknownId)) == nullptr);
    CHECK(call_slot(foo, kRelease).rax == 0);
}

void test_query_interface() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    register_interface<IBaz>();
    register_interface<IFoo>();

    uint64_t out = 0;
    CHECK(call_slot(foo, kQI, u(&kBazId), u(&out)).rax == 0);   // IFoo2 -> IBaz of the same object
    CHECK(out != 0 && c->refs == 2);
    const Proxy* baz = reinterpret_cast<const Proxy*>(out);
    CHECK(call_slot(baz, kBazPing, 1).rax == 2);                // Combo::Ping
    CHECK(unwrap<IBaz>(u(foo)) == static_cast<IBaz*>(c));       // dynamic_cast across the two bases
    CHECK(unwrap<IFoo>(u(foo)) == static_cast<IFoo*>(c));
    CHECK(unwrap<::IUnknown>(u(foo)) == static_cast<::IUnknown*>(static_cast<IFoo2*>(c)));

    out = 7;
    CHECK(static_cast<int32_t>(call_slot(foo, kQI, u(&kUnknownId), u(&out)).rax) < 0);
    CHECK(out == 0);

    CHECK(call_slot(foo, kAddRef).rax == 2);
    CHECK(call_slot(foo, kRelease).rax == 1);
    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

void test_borrowed_return() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    const gta6rt_guest_frame f = call_slot(foo, kFooBorrow);
    const Proxy* baz = reinterpret_cast<const Proxy*>(f.rax);
    CHECK(baz != nullptr && Registry::get().lookup(baz) != nullptr);
    CHECK(c->borrowed->refs == 2);                              // the host's own reference and the proxy's
    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(c->borrowed->refs == 1);                              // the host still owns its object
    c->borrowed->Release();
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

void test_foreign_pointer() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    uint64_t junk[4] = {1, 2, 3, 4};
    const uint64_t before = Registry::get().foreign_count();
    BazImpl* b = new BazImpl;
    const void* baz = wrap<IBaz>(b, true);
    CHECK(call_slot(foo, kFooTake, 1, u(junk)).rax == 11);      // a pointer that is not ours reaches the host as null
    CHECK(c->seen_baz == nullptr);
    CHECK(Registry::get().foreign_count() == before + 1);

    gta6rt_guest_frame f{};
    f.rcx = u(junk);                                            // `this` that is not ours: E_POINTER, no crash
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(foo)->vtable[kFoo2Extra]))(&f, nullptr);
    CHECK(static_cast<int32_t>(f.rax) == static_cast<int32_t>(0x80004003u));
    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(call_slot(foo, kRelease).rax == 0);
}

void test_struct_returns() {
    BazImpl* b = new BazImpl;
    const void* baz = wrap<IBaz>(b, true);
    // large struct: rcx = this, rdx = result buffer, rax = the buffer
    IBaz::Desc out{0, 0, 0};
    gta6rt_guest_frame f = call_slot(baz, kBazGetDesc, u(&out));
    CHECK(out.a == 1 && out.b == 2 && out.c == 3);
    CHECK(f.rax == u(&out));
    // large struct plus real arguments (they start at r8)
    IBaz::Desc d2{0, 0, 0};
    gta6rt_guest_frame g{};
    g.rcx = u(baz);
    g.rdx = u(&d2);
    g.r8 = 5;
    float fl = 2.5f;
    std::memcpy(&g.xmm2, &fl, 4);  // third parameter slot (this, result, x, f): f is slot 3 -> xmm3
    g.xmm3 = g.xmm2;
    g.xmm2 = 0;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(baz)->vtable[kBazDescribe]))(&g, nullptr);
    CHECK(d2.a == 5 && d2.b == 25 && d2.c == 99);
    CHECK(g.rax == u(&d2));
    // 8-byte struct: in rax
    CHECK(call_slot(baz, kBazGetHandle, 0x34).rax == 0x1034);
    // a `this` that is not ours with a hidden pointer does not write the buffer
    uint64_t junk[4] = {1, 2, 3, 4};
    IBaz::Desc untouched{5, 5, 5};
    gta6rt_guest_frame h{};
    h.rcx = u(junk);
    h.rdx = u(&untouched);
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(baz)->vtable[kBazGetDesc]))(&h, nullptr);
    CHECK(untouched.a == 5 && untouched.b == 5 && untouched.c == 5);
    CHECK(call_slot(baz, kRelease).rax == 0);
}

void test_owned_twice() {
    BazImpl* b = new BazImpl;           // refs 1 (handed over)
    const void* p1 = wrap<IBaz>(b, true);
    b->AddRef();                        // the host hands the same object over a second time
    const void* p2 = wrap<IBaz>(b, true);
    CHECK(p1 == p2 && b->refs == 1);    // the extra host reference was given back, one guest reference more
    CHECK(call_slot(p1, kRelease).rax == 1);
    CHECK(call_slot(p1, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}


// host_pointer tells a proxy of this layer from anything else, quietly.
void test_host_pointer() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    const uint64_t foreign_before = Registry::get().foreign_count();
    CHECK(host_pointer(u(foo)) == static_cast<void*>(static_cast<IFoo2*>(c)));  // the interface pointer the host handed over
    CHECK(host_pointer(0) == nullptr);
    uint64_t junk[4] = {1, 2, 3, 4};
    CHECK(host_pointer(u(junk)) == nullptr);                    // an object that is not a proxy (an Xbox-ABI proxy, a host object)
    CHECK(host_pointer(u(c)) == nullptr);
    CHECK(Registry::get().foreign_count() == foreign_before);   // and no complaint about it
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(host_pointer(u(foo)) == nullptr);                     // a released proxy is no proxy any more
    CHECK(g_live_objects == 0);
}

// publish_object: an out-parameter object the host made becomes a proxy; an interface without a table is released.
void test_publish_object() {
    register_interface<IBaz>();
    BazImpl* b = new BazImpl;
    void* slot = static_cast<IBaz*>(b);
    CHECK(publish_object(&slot, InterfaceTraits<IBaz>::iid) == 0);
    CHECK(slot != static_cast<void*>(static_cast<IBaz*>(b)));   // the guest gets the proxy, not the host pointer
    CHECK(Registry::get().lookup(slot) != nullptr);
    CHECK(host_pointer(u(slot)) == static_cast<void*>(static_cast<IBaz*>(b)));
    CHECK(call_slot(slot, kBazPing, 6).rax == 12);              // callable through the proxy's table
    CHECK(b->refs == 1);                                        // the reference handed over is the proxy's
    CHECK(call_slot(slot, kRelease).rax == 0);
    CHECK(g_live_objects == 0);

    void* none = nullptr;                                       // null stays null and is not an error
    CHECK(publish_object(&none, InterfaceTraits<IBaz>::iid) == 0 && none == nullptr);
    CHECK(publish_object(nullptr, InterfaceTraits<IBaz>::iid) == 0);

    BazImpl* lost = new BazImpl;                                // an interface nobody registered
    void* orphan = static_cast<IBaz*>(lost);
    CHECK(publish_object(&orphan, guid_from(&kUnknownId)) == kENoInterface);
    CHECK(orphan == nullptr);                                   // never a host pointer in the guest's hands
    CHECK(g_live_objects == 0);                                 // and the host's reference was given back
}

// The object mapper: an object another layer shows through its own proxy comes out of publish_object as that proxy, and the host
// reference it replaces is given back; objects it does not name, and every object once the mapper is cleared, are wrapped as usual.
BazImpl* g_mapped_host = nullptr;
BazImpl* g_other_layers_object = nullptr;
int g_mapper_calls = 0;
void* map_one_object(void* host, const Guid& riid) {
    ++g_mapper_calls;
    if (host == static_cast<void*>(static_cast<IBaz*>(g_mapped_host)) && riid == InterfaceTraits<IBaz>::iid) {
        ++g_other_layers_object->refs;  // an owned reference of the other layer's object
        return static_cast<IBaz*>(g_other_layers_object);
    }
    return nullptr;
}

void test_object_mapper() {
    register_interface<IBaz>();
    g_mapped_host = new BazImpl;
    g_other_layers_object = new BazImpl;
    Registry::get().set_object_mapper(&map_one_object);

    void* out = static_cast<IBaz*>(g_mapped_host);
    CHECK(publish_object(&out, InterfaceTraits<IBaz>::iid) == 0);
    CHECK(out == static_cast<void*>(static_cast<IBaz*>(g_other_layers_object)));  // the other layer's pointer, not a proxy
    CHECK(Registry::get().lookup(out) == nullptr);
    CHECK(g_other_layers_object->refs == 2);                                       // its own count, one more for the guest
    // The host reference was given back: the host object (its only reference) is gone, and only the other layer's one is live.
    CHECK(g_live_objects == 1);
    g_mapped_host = nullptr;  // freed by that release
    CHECK(g_other_layers_object->Release() == 1);

    BazImpl* plain = new BazImpl;                  // not the mapped one: wrapped as usual
    void* wrapped = static_cast<IBaz*>(plain);
    const int calls_before = g_mapper_calls;
    CHECK(publish_object(&wrapped, InterfaceTraits<IBaz>::iid) == 0);
    CHECK(g_mapper_calls == calls_before + 1);
    CHECK(Registry::get().lookup(wrapped) != nullptr);
    CHECK(call_slot(wrapped, kRelease).rax == 0);

    Registry::get().set_object_mapper(nullptr);    // cleared: the mapper is not asked again
    BazImpl* again = new BazImpl;
    void* second = static_cast<IBaz*>(again);
    const int calls_after = g_mapper_calls;
    CHECK(publish_object(&second, InterfaceTraits<IBaz>::iid) == 0);
    CHECK(g_mapper_calls == calls_after && Registry::get().lookup(second) != nullptr);
    CHECK(call_slot(second, kRelease).rax == 0);

    CHECK(g_other_layers_object->Release() == 0);  // the layer's own last reference
    g_other_layers_object = nullptr;
    CHECK(g_live_objects == 0);
}

// forward_frame: a call that arrived with `this` of another object is run through the typed handler of a proxy, registers intact.
void test_forward_frame() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    const SlotList& foo_slots = slots_of<IFoo2>();
    CHECK(foo_slots.size() == 9);                               // IUnknown 3, IFoo 5, IFoo2 1
    CHECK(&slots_of<IFoo2>() == &foo_slots);                    // built once

    // The guest called slot 8 on some other object `fake_this`; the registers carry the argument.
    uint64_t fake_this_storage[2] = {0, 0};
    gta6rt_guest_frame f{};
    f.rcx = u(fake_this_storage);
    f.rdx = 5;
    f.rax = 0x1234;                                             // stays: the copy is what the handler writes
    CHECK(forward_frame(foo_slots[kFoo2Extra], f, foo) == 1005);
    CHECK(f.rcx == u(fake_this_storage) && f.rax == 0x1234);    // the caller's frame is untouched

    // interface pointer in an argument: the guest's proxy becomes the host object
    BazImpl* b = new BazImpl;
    const void* baz = wrap<IBaz>(b, true);
    gta6rt_guest_frame t{};
    t.rcx = u(fake_this_storage);
    t.rdx = 9;
    t.r8 = u(baz);
    CHECK(forward_frame(foo_slots[kFooTake], t, foo) == 11);
    CHECK(c->seen_a == 9 && c->seen_baz == b);

    // an out-parameter comes back as a proxy
    uint64_t made = 0;
    gta6rt_guest_frame m{};
    m.rcx = u(fake_this_storage);
    m.rdx = u(&made);
    CHECK(forward_frame(foo_slots[kFooMakeBaz], m, foo) == 0);
    CHECK(Registry::get().lookup(reinterpret_cast<const void*>(made)) != nullptr);
    CHECK(call_slot(reinterpret_cast<const void*>(made), kRelease).rax == 0);

    // floats are read from the copied registers (Tick(float, double): xmm1, xmm2)
    float fl = 3.5f;
    double db = 6.25;
    gta6rt_guest_frame k{};
    k.rcx = u(fake_this_storage);
    std::memcpy(&k.xmm1, &fl, 4);
    std::memcpy(&k.xmm2, &db, 8);
    forward_frame(foo_slots[kFooTick], k, foo);
    CHECK(c->seen_f == 3.5f && c->seen_d == 6.25);

    // a struct returned through the hidden pointer (Describe(int, float): this, result, x, f -> r8, xmm3)
    const SlotList& baz_slots = slots_of<IBaz>();
    IBaz::Desc d{0, 0, 0};
    float fl2 = 2.0f;
    gta6rt_guest_frame g{};
    g.rcx = u(fake_this_storage);
    g.rdx = u(&d);
    g.r8 = 4;
    std::memcpy(&g.xmm3, &fl2, 4);
    CHECK(forward_frame(baz_slots[kBazDescribe], g, baz) == u(&d));
    CHECK(d.a == 4 && d.b == 20 && d.c == 99);

    // `proxy` that is not ours: the handler answers E_POINTER like any other bad `this`
    gta6rt_guest_frame bad{};
    bad.rdx = 1;
    CHECK(static_cast<int32_t>(forward_frame(foo_slots[kFoo2Extra], bad, fake_this_storage)) == static_cast<int32_t>(0x80004003u));

    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

// A hand-built proxy of another layer (d3d12_vulkan's Xbox-ABI queue/fence/heap/list proxies are like this): not in the registry,
// first word a vtable of its own, a host object behind it.
struct HandBuilt {
    const void* vtable;
    IUnknown* real;
};
const char g_hand_built_vtable[8] = {};
IUnknown* resolve_hand_built(uint64_t guest) {
    if (!guest || (guest & 7)) return nullptr;
    const auto* h = reinterpret_cast<const HandBuilt*>(static_cast<uintptr_t>(guest));
    return h->vtable == g_hand_built_vtable ? h->real : nullptr;
}

// The foreign resolver: a pointer the registry does not know but the other layer does is the object behind it, not a complaint.
void test_foreign_resolver() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    BazImpl* b = new BazImpl;
    HandBuilt hb{g_hand_built_vtable, static_cast<IBaz*>(b)};

    Registry::get().set_foreign_resolver(&resolve_hand_built);
    const uint64_t foreign_before = Registry::get().foreign_count();
    CHECK(call_slot(foo, kFooTake, 3, u(&hb)).rax == 11);
    CHECK(c->seen_a == 3 && c->seen_baz == static_cast<IBaz*>(b));      // the host object behind the hand-built proxy
    CHECK(Registry::get().foreign_count() == foreign_before);          // nothing foreign about it

    uint64_t junk[4] = {1, 2, 3, 4};                                     // the resolver does not know this one either
    CHECK(call_slot(foo, kFooTake, 4, u(junk)).rax == 11);
    CHECK(c->seen_a == 4 && c->seen_baz == nullptr);
    CHECK(Registry::get().foreign_count() == foreign_before + 1);

    // an object that is not an IBaz behind the hand-built proxy: the cast fails quietly, the host gets null
    struct Plain final : IUnknown {
        int32_t QueryInterface(REFIID, void** out) override { *out = nullptr; return static_cast<int32_t>(0x80004002u); }
        uint32_t AddRef() override { return 2; }
        uint32_t Release() override { return 1; }
    } plain;
    HandBuilt wrong{g_hand_built_vtable, &plain};
    CHECK(call_slot(foo, kFooTake, 5, u(&wrong)).rax == 11);
    CHECK(c->seen_a == 5 && c->seen_baz == nullptr);
    CHECK(Registry::get().foreign_count() == foreign_before + 1);        // known to the resolver, so still not a complaint

    Registry::get().set_foreign_resolver(nullptr);
    CHECK(call_slot(foo, kFooTake, 6, u(&hb)).rax == 11);               // without a resolver it is foreign again
    CHECK(c->seen_baz == nullptr && Registry::get().foreign_count() == foreign_before + 2);

    b->Release();
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

// SlotSpec: where the objects are among a method's arguments, read from its signature.
void test_slot_spec() {
    const SlotList& s = slots_of<IFoo2>();
    const SlotSpec& take = s[kFooTake].spec;                            // Take(int, IBaz*)
    CHECK(take.in_objects == (1u << 1) && take.out_arg == SlotSpec::kNone && !take.hidden_return);
    const SlotSpec& make = s[kFooMakeBaz].spec;                         // MakeBaz(IBaz**)
    CHECK(make.in_objects == 0 && make.out_arg == 0 && !make.out_by_riid && make.out_iid != nullptr);
    CHECK(make.out_iid && *make.out_iid == InterfaceTraits<IBaz>::iid);
    const SlotSpec& any = s[kFooMakeAny].spec;                          // MakeAny(REFIID, void**)
    CHECK(any.in_objects == 0 && any.out_arg == 1 && any.out_by_riid);
    const SlotSpec& tick = s[kFooTick].spec;                            // Tick(float, double)
    CHECK(tick.in_objects == 0 && tick.out_arg == SlotSpec::kNone);
    CHECK(s[kFooBorrow].spec.in_objects == 0 && s[kFooBorrow].spec.out_arg == SlotSpec::kNone);  // the result is not an argument
    const SlotList& baz = slots_of<IBaz>();
    CHECK(baz[kBazGetDesc].spec.hidden_return);                         // a 24-byte struct comes back through a pointer
    CHECK(!baz[kBazGetHandle].spec.hidden_return && !baz[kBazPing].spec.hidden_return);
    CHECK(s[kQI].spec.in_objects == 0 && s[kQI].spec.out_arg == SlotSpec::kNone);  // IUnknown's own slots have no spec
}

// unwrap_words / publish_out: code that handles a call by itself on host objects gets host objects and hands proxies back.
void test_override_words() {
    const SlotList& s = slots_of<IFoo2>();
    BazImpl* b = new BazImpl;
    const void* baz = wrap<IBaz>(b, true);

    uint64_t words[2] = {7, u(baz)};                                    // Take(a, baz)
    unwrap_words(s[kFooTake].spec, words, 2);
    CHECK(words[0] == 7 && words[1] == u(static_cast<IBaz*>(b)));       // the proxy became the host object, the integer stayed
    uint64_t other[2] = {7, 0x1234};
    unwrap_words(s[kFooTake].spec, other, 2);
    CHECK(other[0] == 7 && other[1] == 0x1234);                         // not a proxy: untouched
    HandBuilt hb{g_hand_built_vtable, static_cast<IBaz*>(b)};
    uint64_t hand[2] = {7, u(&hb)};
    unwrap_words(s[kFooTake].spec, hand, 2);
    CHECK(hand[1] == u(&hb));                                           // a hand-built proxy is left to the code that knows it
    SlotSpec hidden;                                                    // with a hidden return pointer the words start one later
    hidden.in_objects = 1u;
    hidden.hidden_return = true;
    uint64_t hw[3] = {0xAAAA, u(baz), 0};
    unwrap_words(hidden, hw, 3);
    CHECK(hw[0] == 0xAAAA && hw[1] == u(static_cast<IBaz*>(b)));
    uint64_t short_words[1] = {u(baz)};                                 // fewer words than the spec reaches: no read past the end
    unwrap_words(s[kFooTake].spec, short_words, 1);
    CHECK(short_words[0] == u(baz));

    // publish_out with a T** out-parameter (MakeBaz): the host object written there becomes a proxy
    BazImpl* made = new BazImpl;
    void* slot = static_cast<IBaz*>(made);
    uint64_t mw[1] = {u(&slot)};
    CHECK(publish_out(s[kFooMakeBaz].spec, mw, 1, 0) == 0);
    CHECK(Registry::get().lookup(slot) != nullptr);
    CHECK(host_pointer(u(slot)) == static_cast<void*>(static_cast<IBaz*>(made)));
    void* published = slot;
    CHECK(publish_out(s[kFooMakeBaz].spec, mw, 1, 0) == 0 && slot == published);   // already a proxy: not wrapped twice
    CHECK(made->refs == 1);
    CHECK(call_slot(slot, kRelease).rax == 0);

    // publish_out with REFIID + void** (MakeAny): the interface is named by the riid word
    BazImpl* any = new BazImpl;
    void* any_slot = static_cast<IBaz*>(any);
    GUID baz_id = kBazId;
    uint64_t aw[2] = {u(&baz_id), u(&any_slot)};
    CHECK(publish_out(s[kFooMakeAny].spec, aw, 2, 0) == 0);
    CHECK(Registry::get().lookup(any_slot) != nullptr);
    CHECK(call_slot(any_slot, kRelease).rax == 0);

    // a failed call: nothing is done, the answer is the call's own
    BazImpl* failed = new BazImpl;
    void* failed_slot = static_cast<IBaz*>(failed);
    uint64_t fw[1] = {u(&failed_slot)};
    CHECK(publish_out(s[kFooMakeBaz].spec, fw, 1, static_cast<int32_t>(0x80004005u)) == static_cast<int32_t>(0x80004005u));
    CHECK(failed_slot == static_cast<void*>(static_cast<IBaz*>(failed)));
    failed->Release();

    // an object a hand-built proxy stands for stays as it is (the resolver knows it)
    Registry::get().set_foreign_resolver(&resolve_hand_built);
    void* hand_slot = &hb;
    uint64_t hs[1] = {u(&hand_slot)};
    CHECK(publish_out(s[kFooMakeBaz].spec, hs, 1, 0) == 0 && hand_slot == static_cast<void*>(&hb));
    Registry::get().set_foreign_resolver(nullptr);

    // no out-parameter, a null out pointer, a null object: nothing to do
    CHECK(publish_out(s[kFooTake].spec, words, 2, 0) == 0);
    uint64_t nullout[1] = {0};
    CHECK(publish_out(s[kFooMakeBaz].spec, nullout, 1, 0) == 0);
    void* nothing = nullptr;
    uint64_t nw[1] = {u(&nothing)};
    CHECK(publish_out(s[kFooMakeBaz].spec, nw, 1, 0) == 0 && nothing == nullptr);

    // an interface this layer has no table for: the object is released and the guest never sees the host pointer
    BazImpl* lost = new BazImpl;
    void* lost_slot = static_cast<IBaz*>(lost);
    GUID unknown_id = kUnknownId;
    uint64_t uw[2] = {u(&unknown_id), u(&lost_slot)};
    CHECK(publish_out(s[kFooMakeAny].spec, uw, 2, 0) == kENoInterface);
    CHECK(lost_slot == nullptr);

    CHECK(call_slot(baz, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

// KnownCall: the caller of forward_frame says which object takes the call and which words are host objects, and the handler looks
// neither of them up again.
void test_known_call() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    const SlotList& foo_slots = slots_of<IFoo2>();
    BazImpl* b = new BazImpl;
    IBaz* host_baz = b;  // a host object: no proxy of it exists
    uint64_t elsewhere[2] = {0, 0};  // `this` as the title passed it: no proxy of this layer

    // the object is taken as given: `proxy` is never looked at
    KnownCall self;
    self.self = static_cast<IFoo2*>(c);
    gta6rt_guest_frame f{};
    f.rdx = 5;
    const uint64_t foreign_before = Registry::get().foreign_count();
    CHECK(forward_frame(foo_slots[kFoo2Extra], f, elsewhere, self) == 1005);
    CHECK(Registry::get().foreign_count() == foreign_before);
    CHECK(static_cast<int32_t>(forward_frame(foo_slots[kFoo2Extra], f, elsewhere)) == static_cast<int32_t>(0x80004003u));  // not known: as before

    // a word that is known to be a host object goes through as it is, outside any HostObjects scope
    gta6rt_guest_frame t{};
    t.rdx = 9;
    t.r8 = u(host_baz);
    const uint64_t foreign_then = Registry::get().foreign_count();
    KnownCall both = self;
    both.host_words = 1u << 1;  // argument 1 of Take(int, IBaz*)
    CHECK(forward_frame(foo_slots[kFooTake], t, elsewhere, both) == 11);
    CHECK(c->seen_a == 9 && c->seen_baz == host_baz && Registry::get().foreign_count() == foreign_then);
    // the bit is the argument's own: with another one set the word is looked up, and is foreign
    both.host_words = 1u << 0;
    CHECK(forward_frame(foo_slots[kFooTake], t, elsewhere, both) == 11);
    CHECK(c->seen_baz == nullptr && Registry::get().foreign_count() == foreign_then + 1);
    // the words without the object: `this` still comes from the proxy
    KnownCall words;
    words.host_words = 1u << 1;
    CHECK(forward_frame(foo_slots[kFooTake], t, foo, words) == 11);
    CHECK(c->seen_baz == host_baz);
    // null stays null
    t.r8 = 0;
    CHECK(forward_frame(foo_slots[kFooTake], t, elsewhere, KnownCall{self.self, 1u << 1}) == 11);
    CHECK(c->seen_baz == nullptr);

    // unwrap_words names what it replaced: a proxy of this layer, and neither a host object nor null
    const void* baz = wrap<IBaz>(b, false);
    const SlotSpec& take = foo_slots[kFooTake].spec;
    uint64_t in[3] = {7, u(baz), 3};
    CHECK(unwrap_words(take, in, 3) == (1u << 1) && in[0] == 7 && in[1] == u(host_baz) && in[2] == 3);
    CHECK(unwrap_words(take, in, 3) == 0 && in[1] == u(host_baz));
    in[1] = 0;
    CHECK(unwrap_words(take, in, 3) == 0 && in[1] == 0);

    // a struct returned through the hidden pointer: a known object is not looked for in the two words that may be swapped
    const SlotList& baz_slots = slots_of<IBaz>();
    IBaz::Desc d{0, 0, 0};
    float fl2 = 2.0f;
    gta6rt_guest_frame g{};
    g.rdx = u(&d);
    g.r8 = 4;
    std::memcpy(&g.xmm3, &fl2, 4);
    KnownCall baz_self;
    baz_self.self = host_baz;
    CHECK(forward_frame(baz_slots[kBazDescribe], g, elsewhere, baz_self) == u(&d));
    CHECK(d.a == 4 && d.b == 20 && d.c == 99);

    CHECK(call_slot(baz, kRelease).rax == 0);
    b->Release();
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

// HostObjects: code that has already taken a call's proxies back to host objects hands the call to a typed handler; the host
// pointers among the words are not foreign inside the scope, and are again outside it.
void test_host_objects_scope() {
    Combo* c = new Combo;
    const void* foo = wrap<IFoo2>(static_cast<IFoo2*>(c), true);
    BazImpl* b = new BazImpl;
    IBaz* host_baz = b;  // a host object: no proxy of it exists

    const uint64_t foreign_before = Registry::get().foreign_count();
    CHECK(call_slot(foo, kFooTake, 20, u(host_baz)).rax == 11);
    CHECK(c->seen_a == 20 && c->seen_baz == nullptr);                    // outside a scope it is foreign
    CHECK(Registry::get().foreign_count() == foreign_before + 1);
    {
        HostObjects scope;
        CHECK(call_slot(foo, kFooTake, 21, u(host_baz)).rax == 11);
        CHECK(c->seen_a == 21 && c->seen_baz == host_baz);               // inside, it goes through as it is
        {
            HostObjects nested;
            CHECK(call_slot(foo, kFooTake, 22, u(host_baz)).rax == 11);
            CHECK(c->seen_baz == host_baz);
        }
        CHECK(call_slot(foo, kFooTake, 23, u(host_baz)).rax == 11);      // leaving the inner scope keeps the outer one
        CHECK(c->seen_a == 23 && c->seen_baz == host_baz);
        CHECK(call_slot(foo, kFooTake, 24, 0).rax == 11);                // null stays null
        CHECK(c->seen_a == 24 && c->seen_baz == nullptr);
    }
    CHECK(Registry::get().foreign_count() == foreign_before + 1);        // none of that was a complaint
    CHECK(call_slot(foo, kFooTake, 25, u(host_baz)).rax == 11);
    CHECK(c->seen_baz == nullptr && Registry::get().foreign_count() == foreign_before + 2);  // and the scope is closed again

    // the scope is per thread
    std::thread other([&] {
        CHECK(!Registry::host_objects_open());
    });
    {
        HostObjects scope;
        other.join();
    }
    b->Release();
    CHECK(call_slot(foo, kRelease).rax == 0);
    CHECK(g_live_objects == 0);
}

}  // namespace

int main() {
    test_host_objects_scope();
    test_known_call();
    test_wrap_and_methods();
    test_out_params();
    test_unregistered_out();
    test_query_interface();
    test_borrowed_return();
    test_foreign_pointer();
    test_struct_returns();
    test_owned_twice();
    test_host_pointer();
    test_publish_object();
    test_object_mapper();
    test_forward_frame();
    test_foreign_resolver();
    test_slot_spec();
    test_override_words();
    std::printf("com_proxy_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
