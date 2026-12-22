// Host-only check of support/guest_facing.h: small COM classes with guest-facing subobjects, called the way the ISA calls a thunk, with
// fabricated Win64 frames. No guest code runs (gdk_wall_test.cpp does that); this pins the translation itself: which address the title
// holds, what a method is given, what the title gets back, and the index check of a table.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

#define GTA6RT_FRAME_FORCE_THUNKS 1  // the arm64 path, on an x86_64 host too

#include "guest_facing.h"

// ---- the ISA of this test: a thunk is an entry of a list, and one address range stands for guest code ------------------------------------

namespace {
std::vector<gta6rt_thunk_desc> g_thunks;
constexpr gta6rt_gva kThunkBase = 0x7000, kGuestCode = 0x90000;
}  // namespace

extern "C" gta6rt_status gta6rt_isa_make_thunk(const gta6rt_thunk_desc* d, gta6rt_gva* out) {
    *out = kThunkBase + 16 * static_cast<gta6rt_gva>(g_thunks.size());
    g_thunks.push_back(*d);
    return GTA6RT_OK;
}
extern "C" int gta6rt_isa_is_guest_code(gta6rt_gva address) { return address == kGuestCode; }

namespace {

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    std::printf("FAIL %s\n", what);
}

// A guest call of table[slot](object, args...): integer arguments in rcx, rdx, r8, r9 and the stack, floats in the xmm register of their position.
struct Arg {
    template <class T>
    Arg(T* p) : bits(reinterpret_cast<uintptr_t>(p)) {}
    Arg(std::nullptr_t) {}
    Arg(uint32_t v) : bits(v) {}
    Arg(uint64_t v) : bits(v) {}
    Arg(float v) : is_float(true) { std::memcpy(&bits, &v, 4); }
    uint64_t bits = 0;
    bool is_float = false;
};
template <class... A>
uint64_t vcall(void* object, unsigned slot, A... rest) {
    const Arg args[] = {Arg(object), Arg(rest)...};
    uint64_t stack[32] = {};  // [rsp] return address, [rsp+8..0x28) shadow space, then the fifth argument
    gta6rt_guest_frame f{};
    uint64_t* ints[4] = {&f.rcx, &f.rdx, &f.r8, &f.r9};
    uint64_t* floats[4] = {&f.xmm0, &f.xmm1, &f.xmm2, &f.xmm3};
    for (size_t i = 0; i < std::size(args); ++i) {
        // The register of the other file holds rubbish, as it may in a real call.
        if (i < 4) {
            *ints[i] = args[i].is_float ? 0xDEADDEADDEADDEADull : args[i].bits;
            *floats[i] = args[i].is_float ? args[i].bits : 0xDEADDEADDEADDEADull;
        } else {
            stack[5 + i - 4] = args[i].bits;
        }
    }
    f.rsp = reinterpret_cast<uintptr_t>(stack);
    const void* const* table = *static_cast<const void* const* const*>(object);
    const gta6rt_thunk_desc& d = g_thunks[(reinterpret_cast<uintptr_t>(table[slot]) - kThunkBase) / 16];
    if (d.kind == GTA6RT_THUNK_FRAME) reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(d.fn))(&f, d.user);
    return f.ret_is_float ? f.xmm0_ret : f.rax;
}
template <class... A>
HRESULT hcall(void* object, unsigned slot, A... rest) {
    return static_cast<HRESULT>(static_cast<uint32_t>(vcall(object, slot, rest...)));
}

// ---- the classes ------------------------------------------------------------------------------------------------------------------------

struct INode : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Make(uint32_t value, INode** out) = 0;                                 // 3
    virtual HRESULT STDMETHODCALLTYPE Join(INode* other, float scale, INode* third, uint32_t extra, uint64_t* out) = 0;  // 4
    virtual uint32_t STDMETHODCALLTYPE Value() = 0;                                                          // 5
    virtual HRESULT STDMETHODCALLTYPE Leave(INode** out) = 0;                                                // 6
    virtual HRESULT STDMETHODCALLTYPE Foreign(IUnknown* object, const GUID& id, void** seen) = 0;            // 7
    virtual HRESULT STDMETHODCALLTYPE Query(REFIID riid, void** out) = 0;                                    // 8
    virtual float STDMETHODCALLTYPE Half(float v) = 0;                                                       // 9
    virtual void STDMETHODCALLTYPE Nothing() = 0;                                                            // 10
};
struct ISide : IUnknown {
    virtual uint32_t STDMETHODCALLTYPE Side(INode* node) = 0;  // 3
};

constexpr GUID kNodeId = {0x0d5e0301, 0x4444, 0x4444, {0x84, 0x44, 1, 2, 3, 4, 5, 6}};
constexpr GUID kSideId = {0x0d5e0302, 0x4444, 0x4444, {0x84, 0x44, 1, 2, 3, 4, 5, 7}};
constexpr GUID kOtherId = {0x0d5e0303, 0x4444, 0x4444, {0x84, 0x44, 1, 2, 3, 4, 5, 8}};
bool same(const GUID& a, const GUID& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

int g_live = 0;
int g_nothing = 0;

struct SideFace {
    static const void* const* guest_table();
};

// Two interfaces that are two bases: the title holds it by two addresses.
class Node final : public INode, public ISide, public rt::gdk::GuestFacing<Node>, public rt::gdk::GuestFacing<Node, SideFace> {
public:
    static const void* const* guest_table();
    explicit Node(uint32_t value) : value_(value) { ++g_live; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (same(riid, kNodeId)) *out = static_cast<INode*>(this);
        else if (same(riid, kSideId)) *out = static_cast<ISide*>(this);
        else return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs_;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE Make(uint32_t value, INode** out) override {
        if (!out) return E_POINTER;
        *out = value ? new Node(value) : nullptr;
        return *out ? S_OK : E_INVALIDARG;
    }
    HRESULT STDMETHODCALLTYPE Join(INode* other, float scale, INode* third, uint32_t extra, uint64_t* out) override {
        const uint32_t second = other ? static_cast<Node*>(other)->value_ : 0;
        const uint32_t last = third ? static_cast<Node*>(third)->value_ : 0;
        *out = value_ * 1000000ull + second * 10000ull + last * 100ull + static_cast<uint64_t>(scale * 4.0f) + extra;
        return S_OK;
    }
    uint32_t STDMETHODCALLTYPE Value() override { return value_; }
    HRESULT STDMETHODCALLTYPE Leave(INode**) override { return E_FAIL; }
    HRESULT STDMETHODCALLTYPE Foreign(IUnknown* object, const GUID& id, void** seen) override {
        *seen = object;
        return same(id, kOtherId) ? S_OK : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE Query(REFIID riid, void** out) override {
        Node* made = new Node(77);
        const HRESULT hr = made->QueryInterface(riid, out);
        made->Release();
        return hr;
    }
    float STDMETHODCALLTYPE Half(float v) override { return v * 0.5f; }
    void STDMETHODCALLTYPE Nothing() override { ++g_nothing; }
    uint32_t STDMETHODCALLTYPE Side(INode* node) override { return value_ + (node ? static_cast<Node*>(node)->value_ : 0); }

private:
    ~Node() { --g_live; }
    ULONG refs_ = 1;
    uint32_t value_;
};

using rt::gdk::from_guest;
using rt::gdk::to_guest;

template <class Face>
HRESULT STDMETHODCALLTYPE node_query_interface(void* self, REFIID riid, void** out) {
    Node* node = from_guest<Node, Face>(self);
    void* host = nullptr;
    const HRESULT hr = node->QueryInterface(riid, out ? &host : nullptr);
    if (out) *out = !host ? nullptr : same(riid, kSideId) ? to_guest<Node, SideFace>(node) : to_guest(node);
    return hr;
}
HRESULT STDMETHODCALLTYPE node_query(void* self, REFIID riid, void** out) {
    void* host = nullptr;
    const HRESULT hr = from_guest<Node>(self)->Query(riid, out ? &host : nullptr);
    return rt::gdk::hand_over<Node, INode>(hr, host, out);
}
uint32_t STDMETHODCALLTYPE node_side(void* self, void* node) { return from_guest<Node, SideFace>(self)->Side(from_guest<Node>(node)); }

using Guest = rt::gdk::GuestObjects<Node>;
const rt::gdk::GuestVtable kNodeTable{
    GDK_SLOT(node_query_interface<Node>), GDK_SLOT(rt::gdk::guest_add_ref<Node>), GDK_SLOT(rt::gdk::guest_release<Node>),
    GDK_METHOD_SLOT(Guest, Node, Make),    GDK_METHOD_SLOT(Guest, Node, Join),
    GDK_METHOD_SLOT(Guest, Node, Value),   GDK_METHOD_SLOT(Guest, Node, Leave),
    GDK_METHOD_SLOT(Guest, Node, Foreign), GDK_METHOD_SLOT_AS(Node, Query, node_query),
    GDK_METHOD_SLOT(Guest, Node, Half),    GDK_METHOD_SLOT(Guest, Node, Nothing),
};
const rt::gdk::GuestVtable kSideTable{
    GDK_SLOT(node_query_interface<SideFace>), GDK_SLOT(rt::gdk::guest_add_ref<Node, SideFace>), GDK_SLOT(rt::gdk::guest_release<Node, SideFace>),
    GDK_METHOD_SLOT_AS(ISide, Side, node_side),
};
const void* const* Node::guest_table() { return kNodeTable.data(); }
const void* const* SideFace::guest_table() { return kSideTable.data(); }

// The generic IUnknown slots, for an object with one address.
class Leaf final : public ISide, public rt::gdk::GuestFacing<Leaf> {
public:
    static const void* const* guest_table();
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out) return E_POINTER;
        *out = same(riid, kSideId) ? static_cast<ISide*>(this) : nullptr;
        if (*out) AddRef();
        return *out ? S_OK : E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { return --refs_; }
    uint32_t STDMETHODCALLTYPE Side(INode*) override { return 5; }
    ULONG refs_ = 1;
};
const rt::gdk::GuestVtable kLeafTable{GDK_UNKNOWN_SLOTS(Leaf), GDK_METHOD_SLOT(Guest, Leaf, Side)};
const void* const* Leaf::guest_table() { return kLeafTable.data(); }

// A table in the wrong order: what the index of a slot is for.
const rt::gdk::Slot kSwapped[] = {GDK_METHOD_SLOT(Guest, Node, Value), GDK_METHOD_SLOT(Guest, Node, Make)};

void test_addresses_and_counts() {
    Node* node = new Node(3);
    void* guest = to_guest(node);
    check(guest != static_cast<void*>(node) && from_guest<Node>(guest) == node, "the title's address is the subobject's and leads back");
    check(*static_cast<const void* const* const*>(guest) == kNodeTable.data(), "its first word is the table");
    check(to_guest(static_cast<Node*>(nullptr)) == nullptr && from_guest<Node>(nullptr) == nullptr, "null stays null both ways");

    check(vcall(guest, 1) == 2 && vcall(guest, 1) == 3 && vcall(guest, 2) == 2 && vcall(guest, 2) == 1, "AddRef and Release move the object's own count");
    void* side = nullptr;
    check(hcall(guest, 0, &kSideId, &side) == S_OK && side == to_guest<Node, SideFace>(node) && side != guest, "a second base is answered at its own address");
    void* back = nullptr;
    check(hcall(side, 0, &kNodeId, &back) == S_OK && back == guest, "and leads back to the first");
    check(vcall(side, 3, nullptr) == 3 && vcall(side, 3, guest) == 6, "a method of the second face, with an object argument and without");
    check(vcall(side, 2) == 2 && vcall(side, 2) == 1, "Release through the second face is the same count");
    void* none = reinterpret_cast<void*>(1);
    check(hcall(guest, 0, &kOtherId, &none) == E_NOINTERFACE && none == nullptr, "an id it does not answer clears the out pointer");
    check(hcall(guest, 0, &kNodeId, nullptr) == E_POINTER, "a null out pointer reaches the method as one");
    check(vcall(guest, 2) == 0 && g_live == 0, "the last Release frees the object");

    Leaf leaf;
    void* leaf_guest = to_guest(&leaf);
    void* same_leaf = nullptr;
    check(hcall(leaf_guest, 0, &kSideId, &same_leaf) == S_OK && same_leaf == leaf_guest && leaf.refs_ == 2, "the generic QueryInterface answers the same address and counts");
    check(hcall(leaf_guest, 0, &kNodeId, &same_leaf) == E_NOINTERFACE && same_leaf == nullptr, "and refuses with a cleared out pointer");
    check(hcall(leaf_guest, 0, &kSideId, nullptr) == E_POINTER, "and answers E_POINTER for no out pointer");
    check(vcall(leaf_guest, 2) == 1 && vcall(leaf_guest, 3, nullptr) == 5, "generic Release and a method");
}

void test_parameters() {
    Node* node = new Node(3);
    void* guest = to_guest(node);
    void* made = nullptr;
    check(hcall(guest, 3, 8u, &made) == S_OK && made && from_guest<Node>(made)->Value() == 8, "an object a method makes is handed over by its guest address");
    void* third = nullptr;
    hcall(guest, 3, 9u, &third);
    void* none = reinterpret_cast<void*>(1);
    check(hcall(guest, 3, 0u, &none) == E_INVALIDARG && none == nullptr, "a null the method writes arrives as null");
    check(hcall(guest, 3, 1u, nullptr) == E_POINTER, "no out pointer reaches the method as none");
    void* untouched = reinterpret_cast<void*>(0x1234);
    check(hcall(guest, 6, &untouched) == E_FAIL && untouched == reinterpret_cast<void*>(0x1234), "a method that writes nothing leaves the title's word alone");

    uint64_t joined = 0;
    check(hcall(guest, 4, made, 1.25f, third, 7u, &joined) == S_OK && joined == 3080900 + 5 + 7, "objects, a float in xmm2 and stack arguments arrive in their positions");
    check(hcall(guest, 4, nullptr, 0.0f, nullptr, 0u, &joined) == S_OK && joined == 3000000, "null objects arrive as null");

    void* seen = nullptr;
    int titles_own = 0;
    check(hcall(guest, 7, &titles_own, &kOtherId, &seen) == S_OK && seen == &titles_own, "an IUnknown is passed on as it is, and a reference reads the title's memory");
    void* queried = nullptr;
    check(hcall(guest, 8, &kNodeId, &queried) == S_OK && queried && from_guest<Node>(queried)->Value() == 77, "hand_over: a void** result by its guest address");
    void* refused = reinterpret_cast<void*>(1);
    check(hcall(guest, 8, &kOtherId, &refused) == E_NOINTERFACE && refused == nullptr, "hand_over: a refusal clears the out pointer");

    float half = 0;
    const uint32_t bits = static_cast<uint32_t>(vcall(guest, 9, 3.0f));
    std::memcpy(&half, &bits, 4);
    check(half == 1.5f, "a float argument and a float result");
    vcall(guest, 10);
    check(g_nothing == 1, "a void method");

    for (void* p : {made, third, queried, guest}) vcall(p, 2);
    check(g_live == 0, "every object is gone");
}

void test_index_and_callbacks() {
    for (size_t i = 3; i < std::size(kNodeTable); ++i) {
        const auto& record = rt::gdk::detail::vtable_registry()[0];
        check(record.slots[i].index == static_cast<int>(i), record.slots[i].name);
    }
    check(rt::gdk::detail::vtable_registry()[0].slots[0].index == -1, "a slot made from a plain function has no index");
    check(rt::gdk::detail::vtable_registry()[1].slots[3].index == 3, "the second base's method is counted in its own interface");
    check(kSwapped[0].index == 5 && kSwapped[1].index == 3, "slots in the wrong order show it");
    check(std::strcmp(rt::gdk::detail::vtable_registry()[0].slots[4].name, "Node::Join") == 0, "a slot is named after its method");

    Node* node = new Node(4);
    using Callback = void (*)(INode*);
    const auto guest_fn = reinterpret_cast<Callback>(static_cast<uintptr_t>(kGuestCode));
    const auto host_fn = reinterpret_cast<Callback>(static_cast<uintptr_t>(0x1000));
    check(static_cast<void*>(rt::gdk::callback_object<INode>(guest_fn, node)) == to_guest(node), "a callback of guest code is given the guest address");
    check(rt::gdk::callback_object<INode>(host_fn, node) == static_cast<INode*>(node), "a host callback is given the host pointer");
    check(rt::gdk::callback_object<INode>(guest_fn, static_cast<Node*>(nullptr)) == nullptr, "no object stays none");
    node->Release();
}

}  // namespace

int main() {
    rt::gdk::materialize_guest_vtables();
    check(g_thunks.size() == 11 + 4 + 4, "one thunk per slot");
    for (const gta6rt_thunk_desc& d : g_thunks) check(d.kind == GTA6RT_THUNK_FRAME, d.debug_name);
    test_addresses_and_counts();
    test_parameters();
    test_index_and_callbacks();
    std::printf("guest_facing_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
