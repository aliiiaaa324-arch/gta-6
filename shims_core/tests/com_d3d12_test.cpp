// Host-only test of the generated D3D12 slot tables (include/gta6rt/com_tables_d3d12.hpp) and the structure translators
// (include/gta6rt/com_d3d12_structs.hpp) against the real D3D12 header: fake objects behind guest-visible proxies, calls
// made through the proxies' vtable slots with fabricated Win64 frames. No guest code runs.
//
// Build: the d3d12.h must be the RetVal form (d3d12_vulkan/tools/patch_d3d12_retval.py) so that the virtual methods have
// the hidden result pointer after `this` in their declarations, like the guest's ABI.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

// Host-only: the thunk of a frame handler is the handler itself (no guest runs), which also forces the arm64 code path of
// slot_address on x86_64 hosts.
#define GTA6RT_FRAME_FORCE_THUNKS 1

#include <d3d12.h>

#include <gta6rt/com_tables_d3d12.hpp>

extern "C" gta6rt_status gta6rt_isa_make_thunk(const gta6rt_thunk_desc* desc, gta6rt_gva* out) {
    *out = reinterpret_cast<gta6rt_gva>(desc->fn);
    return GTA6RT_OK;
}

namespace {

using namespace gta6rt::com;

int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            ++g_failed;                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);                  \
        }                                                                     \
    } while (0)

int g_live = 0;

// IUnknown + ID3D12Object + ID3D12DeviceChild methods every fake needs.
#define FAKE_OBJECT(Self)                                                                                          \
    uint32_t refs = 1;                                                                                             \
    Self() { ++g_live; }                                                                                           \
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override { *out = nullptr; return E_NOINTERFACE; } \
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }                                                   \
    ULONG STDMETHODCALLTYPE Release() override { const uint32_t r = --refs; if (!r) { --g_live; delete this; } return r; } \
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_FAIL; }                    \
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return S_OK; }                 \
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return S_OK; }          \
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { return S_OK; }                                           \
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void**) override { return E_FAIL; }

struct FakeFence final : ID3D12Fence {
    FAKE_OBJECT(FakeFence)
    UINT64 value = 40;
    UINT64 seen_signal = 0, seen_event_value = 0;
    HANDLE seen_event = nullptr;
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override { return value; }
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64 v, HANDLE e) override { seen_event_value = v; seen_event = e; return 7; }
    HRESULT STDMETHODCALLTYPE Signal(UINT64 v) override { seen_signal = v; value = v; return S_OK; }
};

struct FakeList final : ID3D12CommandList {
    FAKE_OBJECT(FakeList)
    D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE GetType() override { return D3D12_COMMAND_LIST_TYPE_COPY; }
};

struct FakeResource final : ID3D12Resource {
    FAKE_OBJECT(FakeResource)
    HRESULT STDMETHODCALLTYPE Map(UINT, const D3D12_RANGE*, void**) override { return S_OK; }
    void STDMETHODCALLTYPE Unmap(UINT, const D3D12_RANGE*) override {}
    D3D12_RESOURCE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_RESOURCE_DESC* r) override { r->Width = 4096; return r; }
    D3D12_GPU_VIRTUAL_ADDRESS STDMETHODCALLTYPE GetGPUVirtualAddress() override { return 0x1122334455ull; }
    HRESULT STDMETHODCALLTYPE WriteToSubresource(UINT, const D3D12_BOX*, const void*, UINT, UINT) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ReadFromSubresource(void*, UINT, UINT, UINT, const D3D12_BOX*) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetHeapProperties(D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS*) override { return S_OK; }
};

struct FakeRoot final : ID3D12RootSignature {
    FAKE_OBJECT(FakeRoot)
};

struct FakeQueue final : ID3D12CommandQueue {
    FAKE_OBJECT(FakeQueue)
    UINT seen_count = 0;
    std::vector<ID3D12CommandList*> seen_lists;
    ID3D12Fence* seen_fence = nullptr;
    UINT64 seen_value = 0;
    void STDMETHODCALLTYPE UpdateTileMappings(ID3D12Resource*, UINT, const D3D12_TILED_RESOURCE_COORDINATE*, const D3D12_TILE_REGION_SIZE*, ID3D12Heap*, UINT, const D3D12_TILE_RANGE_FLAGS*, const UINT*, const UINT*, D3D12_TILE_MAPPING_FLAGS) override {}
    void STDMETHODCALLTYPE CopyTileMappings(ID3D12Resource*, const D3D12_TILED_RESOURCE_COORDINATE*, ID3D12Resource*, const D3D12_TILED_RESOURCE_COORDINATE*, const D3D12_TILE_REGION_SIZE*, D3D12_TILE_MAPPING_FLAGS) override {}
    void STDMETHODCALLTYPE ExecuteCommandLists(UINT n, ID3D12CommandList* const* lists) override {
        seen_count = n;
        seen_lists.assign(lists, lists + n);
    }
    void STDMETHODCALLTYPE SetMarker(UINT, const void*, UINT) override {}
    void STDMETHODCALLTYPE BeginEvent(UINT, const void*, UINT) override {}
    void STDMETHODCALLTYPE EndEvent() override {}
    HRESULT STDMETHODCALLTYPE Signal(ID3D12Fence* f, UINT64 v) override { seen_fence = f; seen_value = v; return 3; }
    HRESULT STDMETHODCALLTYPE Wait(ID3D12Fence* f, UINT64 v) override { seen_fence = f; seen_value = v; return 4; }
    HRESULT STDMETHODCALLTYPE GetTimestampFrequency(UINT64* p) override { *p = 1000000000ull; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetClockCalibration(UINT64* a, UINT64* b) override { *a = 1; *b = 2; return S_OK; }
    D3D12_COMMAND_QUEUE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_COMMAND_QUEUE_DESC* r) override { r->Priority = 77; r->NodeMask = 5; return r; }
};

uint64_t u(const void* p) { return reinterpret_cast<uint64_t>(p); }

// The slot index of "Interface::Method" in the vtable of Leaf.
template <class Leaf>
unsigned slot_of(const char* name) {
    SlotList list;
    InterfaceTraits<Leaf>::template slots<Leaf>(list);
    for (unsigned i = 0; i < list.size(); ++i)
        if (std::string(list[i].name) == name) return i;
    std::printf("no slot %s\n", name);
    return ~0u;
}

gta6rt_guest_frame call(const void* proxy, unsigned slot, uint64_t a1 = 0, uint64_t a2 = 0, uint64_t a3 = 0) {
    const auto* p = static_cast<const Proxy*>(proxy);
    gta6rt_guest_frame f{};
    f.rcx = u(proxy);
    f.rdx = a1;
    f.r8 = a2;
    f.r9 = a3;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(p->vtable[slot]))(&f, nullptr);
    return f;
}

// The console's C convention for a method that returns a struct: the result buffer in RCX, the object in RDX (the retail title was
// measured calling the device's GetCustomHeapProperties like this). The PC form, which `call` makes, has the object in RCX.
gta6rt_guest_frame call_c_form(const void* proxy, unsigned slot, uint64_t buffer, uint64_t a2 = 0, uint64_t a3 = 0) {
    const auto* p = static_cast<const Proxy*>(proxy);
    gta6rt_guest_frame f{};
    f.rcx = buffer;
    f.rdx = u(proxy);
    f.r8 = a2;
    f.r9 = a3;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(p->vtable[slot]))(&f, nullptr);
    return f;
}

void test_tables() {
    register_d3d12_interfaces();
    CHECK(Registry::get().find(InterfaceTraits<ID3D12Fence>::iid) != nullptr);
    CHECK(Registry::get().find(InterfaceTraits<ID3D12CommandQueue>::iid) != nullptr);
    CHECK(Registry::get().find(InterfaceTraits<ID3D12Device>::iid) != nullptr);
    CHECK(Registry::get().find(InterfaceTraits<ID3D12GraphicsCommandList7>::iid) != nullptr);
    SlotList l;
    InterfaceTraits<ID3D12Fence>::slots<ID3D12Fence>(l);
    CHECK(l.size() == 3 + 4 + 1 + 3);          // IUnknown, ID3D12Object, ID3D12DeviceChild, ID3D12Fence
    l.clear();
    InterfaceTraits<ID3D12CommandQueue>::slots<ID3D12CommandQueue>(l);
    CHECK(l.size() == 3 + 4 + 1 + 11);
    // slot positions match the compiler's vtable of a real class: call a fake through the table's slot order
    CHECK(slot_of<ID3D12Fence>("ID3D12Fence::Signal") == 10);
    CHECK(slot_of<ID3D12Fence>("ID3D12Object::SetName") == 6);
    // the console list's slot 146 is the enhanced Barrier, which d3d12_xs_device.cpp maps to PC slot 80 (static_assert there): the
    // table must have the method at that slot, and as a real handler (it was a stub that dropped every barrier)
    CHECK(slot_of<ID3D12GraphicsCommandList8>("ID3D12GraphicsCommandList7::Barrier") == 80);
    CHECK(slot_of<ID3D12GraphicsCommandList8>("ID3D12GraphicsCommandList::Reset") == 10);
    SlotList lists;
    InterfaceTraits<ID3D12GraphicsCommandList8>::slots<ID3D12GraphicsCommandList8>(lists);
    CHECK(lists.size() > 80 && std::string(lists[80].name) == "ID3D12GraphicsCommandList7::Barrier");
}

void test_fence_and_queue() {
    FakeFence* fence = new FakeFence;
    const void* fp = wrap<ID3D12Fence>(fence, true);
    CHECK(call(fp, slot_of<ID3D12Fence>("ID3D12Fence::GetCompletedValue")).rax == 40);
    gta6rt_guest_frame f = call(fp, slot_of<ID3D12Fence>("ID3D12Fence::SetEventOnCompletion"), 99, 0xabc);
    CHECK(static_cast<uint32_t>(f.rax) == 7 && fence->seen_event_value == 99 && fence->seen_event == reinterpret_cast<HANDLE>(0xabc));
    CHECK(static_cast<uint32_t>(call(fp, slot_of<ID3D12Fence>("ID3D12Fence::Signal"), 123).rax) == 0 && fence->seen_signal == 123);

    FakeQueue* q = new FakeQueue;
    const void* qp = wrap<ID3D12CommandQueue>(q, true);
    CHECK(static_cast<uint32_t>(call(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::Signal"), u(fp), 55).rax) == 3);
    CHECK(q->seen_fence == fence && q->seen_value == 55);          // the proxy became the host fence
    CHECK(static_cast<uint32_t>(call(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::Wait"), u(fp), 56).rax) == 4);

    FakeList *l1 = new FakeList, *l2 = new FakeList;
    const void* arr[2] = {wrap<ID3D12CommandList>(l1, true), wrap<ID3D12CommandList>(l2, true)};
    call(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::ExecuteCommandLists"), 2, u(arr));
    CHECK(q->seen_count == 2 && q->seen_lists[0] == l1 && q->seen_lists[1] == l2);

    // GetDesc in the RetVal form: rdx is the result buffer, the host writes it and it comes back in rax
    D3D12_COMMAND_QUEUE_DESC desc{};
    f = call(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::GetDesc"), u(&desc));
    CHECK(desc.Priority == 77 && desc.NodeMask == 5 && f.rax == u(&desc));
    UINT64 freq = 0;
    call(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::GetTimestampFrequency"), u(&freq));
    CHECK(freq == 1000000000ull);

    CHECK(call(qp, 2).rax == 0);
    CHECK(call(arr[0], 2).rax == 0);
    CHECK(call(arr[1], 2).rax == 0);
    CHECK(call(fp, 2).rax == 0);
    CHECK(g_live == 0);
}

// A method that returns a struct is called in the PC order (the object first) and in the console's (the result buffer first): both reach
// the host object, in the same way for every method of the RetVal form, and anything else is refused without writing.
void test_struct_return_forms() {
    FakeResource* res = new FakeResource;
    const void* rp = wrap<ID3D12Resource>(res, true);
    const unsigned get_desc = slot_of<ID3D12Resource>("ID3D12Resource::GetDesc");

    D3D12_RESOURCE_DESC pc{};
    gta6rt_guest_frame f = call(rp, get_desc, u(&pc));
    CHECK(pc.Width == 4096 && f.rax == u(&pc));

    D3D12_RESOURCE_DESC console{};
    f = call_c_form(rp, get_desc, u(&console));
    CHECK(console.Width == 4096 && f.rax == u(&console));

    // methods of the same object that return in a register are not touched by either order
    CHECK(call(rp, slot_of<ID3D12Resource>("ID3D12Resource::GetGPUVirtualAddress")).rax == 0x1122334455ull);

    // two words that are no proxy: nothing is written through either, whichever order they are in
    D3D12_RESOURCE_DESC none{}, other{};
    gta6rt_guest_frame bad{};
    bad.rcx = u(&other);
    bad.rdx = u(&none);
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(rp)->vtable[get_desc]))(&bad, nullptr);
    CHECK(none.Width == 0 && other.Width == 0);
    // a null object: refused, the buffer untouched
    D3D12_RESOURCE_DESC untouched{};
    gta6rt_guest_frame null_object{};
    null_object.rcx = u(&untouched);
    null_object.rdx = 0;
    reinterpret_cast<gta6rt_frame_handler>(const_cast<void*>(static_cast<const Proxy*>(rp)->vtable[get_desc]))(&null_object, nullptr);
    CHECK(untouched.Width == 0);

    // the other struct-returning method of the queue, in the console's order
    FakeQueue* q = new FakeQueue;
    const void* qp = wrap<ID3D12CommandQueue>(q, true);
    D3D12_COMMAND_QUEUE_DESC qdesc{};
    f = call_c_form(qp, slot_of<ID3D12CommandQueue>("ID3D12CommandQueue::GetDesc"), u(&qdesc));
    CHECK(qdesc.Priority == 77 && qdesc.NodeMask == 5 && f.rax == u(&qdesc));

    CHECK(call(rp, 2).rax == 0);
    CHECK(call(qp, 2).rax == 0);
    CHECK(g_live == 0);
}

using namespace gta6rt::frame;

void test_barriers() {
    FakeResource *a = new FakeResource, *b = new FakeResource;
    const void* pa = wrap<ID3D12Resource>(a, true);
    const void* pb = wrap<ID3D12Resource>(b, true);
    D3D12_RESOURCE_BARRIER g[3] = {};
    g[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    g[0].Transition.pResource = reinterpret_cast<ID3D12Resource*>(const_cast<void*>(pa));
    g[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    g[1].Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    g[1].Aliasing.pResourceBefore = nullptr;
    g[1].Aliasing.pResourceAfter = reinterpret_cast<ID3D12Resource*>(const_cast<void*>(pb));
    g[2].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    g[2].UAV.pResource = reinterpret_cast<ID3D12Resource*>(const_cast<void*>(pa));
    gta6rt_guest_frame f{};
    f.rcx = 3;       // NumBarriers
    f.rdx = u(g);    // pBarriers
    ArgHolder<const D3D12_RESOURCE_BARRIER*, UINT> h(&f, 1);
    const D3D12_RESOURCE_BARRIER* out = h.get();
    CHECK(out != nullptr && out != g);
    CHECK(out[0].Transition.pResource == a && out[0].Transition.StateBefore == D3D12_RESOURCE_STATE_COPY_DEST);
    CHECK(out[1].Aliasing.pResourceBefore == nullptr && out[1].Aliasing.pResourceAfter == b);
    CHECK(out[2].UAV.pResource == a);
    CHECK(g[0].Transition.pResource != a);   // the guest's own array is not modified
    gta6rt_guest_frame none{};
    ArgHolder<const D3D12_RESOURCE_BARRIER*, UINT> hn(&none, 1);
    CHECK(hn.get() == nullptr);

    // CopyTextureRegion's location
    D3D12_TEXTURE_COPY_LOCATION loc{};
    loc.pResource = reinterpret_cast<ID3D12Resource*>(const_cast<void*>(pb));
    loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    loc.SubresourceIndex = 9;
    gta6rt_guest_frame f2{};
    f2.rdx = u(&loc);
    ArgHolder<const D3D12_TEXTURE_COPY_LOCATION*, void> hl(&f2, 1);
    CHECK(hl.get()->pResource == b && hl.get()->SubresourceIndex == 9);

    call(pa, 2);
    call(pb, 2);
    CHECK(g_live == 0);
}

// The enhanced barriers (Barrier on ID3D12GraphicsCommandList7): groups of texture, buffer and global barriers. The resources inside
// the texture and buffer groups are the guest's proxies and must reach the host as the host objects; nothing of the guest's is written.
void test_barrier_groups() {
    FakeResource *a = new FakeResource, *b = new FakeResource;
    const void* pa = wrap<ID3D12Resource>(a, true);
    const void* pb = wrap<ID3D12Resource>(b, true);
    auto res = [](const void* p) { return reinterpret_cast<ID3D12Resource*>(const_cast<void*>(p)); };

    D3D12_TEXTURE_BARRIER tex[3] = {};
    tex[0].pResource = res(pa);
    tex[0].LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST;
    tex[0].LayoutAfter = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
    tex[0].Subresources.IndexOrFirstMipLevel = 2;
    tex[1].pResource = res(pb);
    tex[1].SyncBefore = D3D12_BARRIER_SYNC_COPY;
    tex[2].pResource = res(pa);
    tex[2].Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;
    D3D12_BUFFER_BARRIER buf[2] = {};
    buf[0].pResource = res(pb);
    buf[0].Offset = 64;
    buf[0].Size = 4096;
    buf[1].pResource = res(pa);
    buf[1].AccessAfter = D3D12_BARRIER_ACCESS_UNORDERED_ACCESS;
    D3D12_GLOBAL_BARRIER glob[1] = {};
    glob[0].SyncBefore = D3D12_BARRIER_SYNC_ALL;

    D3D12_BARRIER_GROUP groups[4] = {};
    groups[0].Type = D3D12_BARRIER_TYPE_TEXTURE;
    groups[0].NumBarriers = 2;
    groups[0].pTextureBarriers = tex;
    groups[1].Type = D3D12_BARRIER_TYPE_BUFFER;
    groups[1].NumBarriers = 2;
    groups[1].pBufferBarriers = buf;
    groups[2].Type = D3D12_BARRIER_TYPE_GLOBAL;
    groups[2].NumBarriers = 1;
    groups[2].pGlobalBarriers = glob;
    groups[3].Type = D3D12_BARRIER_TYPE_TEXTURE;      // a second texture group: the copies must not overlap the first's
    groups[3].NumBarriers = 1;
    groups[3].pTextureBarriers = tex + 2;

    gta6rt_guest_frame f{};
    f.rcx = 4;            // NumBarrierGroups
    f.rdx = u(groups);    // pBarrierGroups
    ArgHolder<const D3D12_BARRIER_GROUP*, UINT32> h(&f, 1);
    const D3D12_BARRIER_GROUP* out = h.get();
    CHECK(out != nullptr && out != groups);
    CHECK(out[0].Type == D3D12_BARRIER_TYPE_TEXTURE && out[0].NumBarriers == 2);
    CHECK(out[0].pTextureBarriers != tex && out[0].pTextureBarriers[0].pResource == a && out[0].pTextureBarriers[1].pResource == b);
    CHECK(out[0].pTextureBarriers[0].LayoutBefore == D3D12_BARRIER_LAYOUT_COPY_DEST &&
          out[0].pTextureBarriers[0].LayoutAfter == D3D12_BARRIER_LAYOUT_SHADER_RESOURCE &&
          out[0].pTextureBarriers[0].Subresources.IndexOrFirstMipLevel == 2);
    CHECK(out[0].pTextureBarriers[1].SyncBefore == D3D12_BARRIER_SYNC_COPY);
    CHECK(out[1].Type == D3D12_BARRIER_TYPE_BUFFER && out[1].NumBarriers == 2);
    CHECK(out[1].pBufferBarriers != buf && out[1].pBufferBarriers[0].pResource == b && out[1].pBufferBarriers[1].pResource == a);
    CHECK(out[1].pBufferBarriers[0].Offset == 64 && out[1].pBufferBarriers[0].Size == 4096);
    CHECK(out[1].pBufferBarriers[1].AccessAfter == D3D12_BARRIER_ACCESS_UNORDERED_ACCESS);
    CHECK(out[2].Type == D3D12_BARRIER_TYPE_GLOBAL && out[2].NumBarriers == 1 && out[2].pGlobalBarriers == glob);   // names no object
    CHECK(out[3].Type == D3D12_BARRIER_TYPE_TEXTURE && out[3].NumBarriers == 1 && out[3].pTextureBarriers != tex + 2);
    CHECK(out[3].pTextureBarriers[0].pResource == a && out[3].pTextureBarriers[0].Flags == D3D12_TEXTURE_BARRIER_FLAG_DISCARD);
    // the two texture groups' copies do not overlap: the second one's resource is intact after the first one's were rewritten
    CHECK(out[3].pTextureBarriers != out[0].pTextureBarriers && out[3].pTextureBarriers != out[0].pTextureBarriers + 1);
    // the guest's own arrays are not modified: they still name the proxies
    CHECK(tex[0].pResource == res(pa) && tex[1].pResource == res(pb) && tex[2].pResource == res(pa));
    CHECK(buf[0].pResource == res(pb) && buf[1].pResource == res(pa));
    CHECK(groups[0].pTextureBarriers == tex && groups[1].pBufferBarriers == buf && groups[2].pGlobalBarriers == glob);
    CHECK(groups[3].pTextureBarriers == tex + 2);

    // no groups at all: a null array stays null; a count of zero never reads the array (a pointer that cannot be read is fine)
    gta6rt_guest_frame none{};
    ArgHolder<const D3D12_BARRIER_GROUP*, UINT32> hn(&none, 1);
    CHECK(hn.get() == nullptr);
    gta6rt_guest_frame zero{};
    zero.rcx = 0;
    zero.rdx = 0x10;
    ArgHolder<const D3D12_BARRIER_GROUP*, UINT32> hz(&zero, 1);
    (void)hz.get();   // reaching here without a fault is the check
    CHECK(true);

    // a group that says "texture" with a null array and a count (the title's mistake) is passed through without a read
    D3D12_BARRIER_GROUP odd[2] = {};
    odd[0].Type = D3D12_BARRIER_TYPE_TEXTURE;
    odd[0].NumBarriers = 3;
    odd[0].pTextureBarriers = nullptr;
    odd[1].Type = D3D12_BARRIER_TYPE_BUFFER;
    odd[1].NumBarriers = 0;
    odd[1].pBufferBarriers = nullptr;
    gta6rt_guest_frame fo{};
    fo.rcx = 2;
    fo.rdx = u(odd);
    ArgHolder<const D3D12_BARRIER_GROUP*, UINT32> ho(&fo, 1);
    CHECK(ho.get() != nullptr && ho.get()[0].pTextureBarriers == nullptr && ho.get()[1].NumBarriers == 0);

    call(pa, 2);
    call(pb, 2);
    CHECK(g_live == 0);
}

// The same method through the proxy's table, the way the console list's slot 146 reaches it on arm64 (a host list behind a proxy, the
// typed handler of PC slot 80 called with the title's words). The host list is an object whose vtable is built by hand: the list
// interface has more than a hundred methods and only this one matters here; any other slot called is counted.
struct BarrierSpy {
    void* const* vtbl;   // first: the object is handed around as a COM interface pointer
    unsigned refs = 1;
    unsigned calls = 0;
    unsigned other_calls = 0;
    UINT32 group_count = 0;
    const void* groups_seen = nullptr;
    int types[4] = {};
    UINT32 nums[4] = {};
    ID3D12Resource* texture_resource = nullptr;
    ID3D12Resource* buffer_resource = nullptr;
    const void* global_array = nullptr;
    UINT64 buffer_size = 0;
    D3D12_BARRIER_LAYOUT layout_after = D3D12_BARRIER_LAYOUT_UNDEFINED;
};
HRESULT spy_query_interface(BarrierSpy*, const IID*, void** out) { *out = nullptr; return E_NOINTERFACE; }
ULONG spy_add_ref(BarrierSpy* self) { return ++self->refs; }
ULONG spy_release(BarrierSpy* self) {
    const unsigned r = --self->refs;
    if (!r) { --g_live; delete self; }
    return r;
}
void spy_other(BarrierSpy* self) { ++self->other_calls; }
void spy_barrier(BarrierSpy* self, UINT32 n, const D3D12_BARRIER_GROUP* groups) {
    ++self->calls;
    self->group_count = n;
    self->groups_seen = groups;
    for (UINT32 i = 0; groups && i < n && i < 4; ++i) {   // the arrays are the call's: read them now
        self->types[i] = groups[i].Type;
        self->nums[i] = groups[i].NumBarriers;
        if (groups[i].Type == D3D12_BARRIER_TYPE_TEXTURE && groups[i].NumBarriers && groups[i].pTextureBarriers) {
            self->texture_resource = groups[i].pTextureBarriers[0].pResource;
            self->layout_after = groups[i].pTextureBarriers[0].LayoutAfter;
        } else if (groups[i].Type == D3D12_BARRIER_TYPE_BUFFER && groups[i].NumBarriers && groups[i].pBufferBarriers) {
            self->buffer_resource = groups[i].pBufferBarriers[0].pResource;
            self->buffer_size = groups[i].pBufferBarriers[0].Size;
        } else if (groups[i].Type == D3D12_BARRIER_TYPE_GLOBAL) {
            self->global_array = groups[i].pGlobalBarriers;
        }
    }
}

void test_barrier_slot() {
    SlotList lists;
    InterfaceTraits<ID3D12GraphicsCommandList7>::slots<ID3D12GraphicsCommandList7>(lists);
    constexpr unsigned kBarrier = 80;
    CHECK(lists.size() > kBarrier && std::string(lists[kBarrier].name) == "ID3D12GraphicsCommandList7::Barrier");
    if (lists.size() <= kBarrier) return;
    std::vector<void*> vtbl(lists.size(), reinterpret_cast<void*>(&spy_other));
    vtbl[0] = reinterpret_cast<void*>(&spy_query_interface);
    vtbl[1] = reinterpret_cast<void*>(&spy_add_ref);
    vtbl[2] = reinterpret_cast<void*>(&spy_release);
    vtbl[kBarrier] = reinterpret_cast<void*>(&spy_barrier);
    auto* spy = new BarrierSpy;
    ++g_live;
    spy->vtbl = vtbl.data();
    const void* list = wrap<ID3D12GraphicsCommandList7>(reinterpret_cast<ID3D12GraphicsCommandList7*>(spy), true);

    FakeResource *a = new FakeResource, *b = new FakeResource;
    const void* pa = wrap<ID3D12Resource>(a, true);
    const void* pb = wrap<ID3D12Resource>(b, true);
    auto res = [](const void* p) { return reinterpret_cast<ID3D12Resource*>(const_cast<void*>(p)); };
    D3D12_TEXTURE_BARRIER tex{};
    tex.pResource = res(pa);
    tex.LayoutAfter = D3D12_BARRIER_LAYOUT_RENDER_TARGET;
    D3D12_BUFFER_BARRIER buf{};
    buf.pResource = res(pb);
    buf.Size = 512;
    D3D12_GLOBAL_BARRIER glob{};
    D3D12_BARRIER_GROUP groups[3] = {};
    groups[0].Type = D3D12_BARRIER_TYPE_TEXTURE;
    groups[0].NumBarriers = 1;
    groups[0].pTextureBarriers = &tex;
    groups[1].Type = D3D12_BARRIER_TYPE_BUFFER;
    groups[1].NumBarriers = 1;
    groups[1].pBufferBarriers = &buf;
    groups[2].Type = D3D12_BARRIER_TYPE_GLOBAL;
    groups[2].NumBarriers = 1;
    groups[2].pGlobalBarriers = &glob;

    call(list, kBarrier, 3, u(groups));
    CHECK(spy->calls == 1 && spy->other_calls == 0);   // the host method ran (a stub would not have reached it)
    CHECK(spy->group_count == 3 && spy->groups_seen != nullptr && spy->groups_seen != groups);
    CHECK(spy->types[0] == D3D12_BARRIER_TYPE_TEXTURE && spy->types[1] == D3D12_BARRIER_TYPE_BUFFER && spy->types[2] == D3D12_BARRIER_TYPE_GLOBAL);
    CHECK(spy->texture_resource == a && spy->layout_after == D3D12_BARRIER_LAYOUT_RENDER_TARGET);   // the host objects, not the proxies
    CHECK(spy->buffer_resource == b && spy->buffer_size == 512);
    CHECK(spy->global_array == &glob);
    CHECK(tex.pResource == res(pa) && buf.pResource == res(pb) && groups[0].pTextureBarriers == &tex);   // the guest's own data untouched

    // no groups: the host is called with a null array and a zero count
    call(list, kBarrier, 0, 0);
    CHECK(spy->calls == 2 && spy->group_count == 0 && spy->groups_seen == nullptr && spy->other_calls == 0);

    call(list, 2);
    call(pa, 2);
    call(pb, 2);
    CHECK(g_live == 0);
}

void test_pipeline_descs() {
    FakeRoot* root = new FakeRoot;
    const void* rp = wrap<ID3D12RootSignature>(root, true);
    D3D12_GRAPHICS_PIPELINE_STATE_DESC gd{};
    gd.pRootSignature = reinterpret_cast<ID3D12RootSignature*>(const_cast<void*>(rp));
    gd.NumRenderTargets = 2;
    gd.SampleMask = 0xffff;
    gta6rt_guest_frame f{};
    f.rcx = u(&gd);
    ArgHolder<const D3D12_GRAPHICS_PIPELINE_STATE_DESC*, void> hg(&f, 0);
    CHECK(hg.get()->pRootSignature == root && hg.get()->NumRenderTargets == 2 && hg.get()->SampleMask == 0xffff);
    D3D12_COMPUTE_PIPELINE_STATE_DESC cd{};
    cd.pRootSignature = gd.pRootSignature;
    cd.NodeMask = 3;
    f.rcx = u(&cd);
    ArgHolder<const D3D12_COMPUTE_PIPELINE_STATE_DESC*, void> hc(&f, 0);
    CHECK(hc.get()->pRootSignature == root && hc.get()->NodeMask == 3);

    // a stream: root signature, vertex shader, sample mask, flags, then a type the walker does not know
    struct alignas(void*) SubRoot { UINT type; ID3D12RootSignature* v; };
    struct alignas(void*) SubShader { UINT type; D3D12_SHADER_BYTECODE v; };
    struct alignas(void*) SubUint { UINT type; UINT v; };
    struct Stream { SubRoot root; SubShader vs; SubUint mask; SubUint flags; SubUint unknown; } st{};
    st.root = {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, gd.pRootSignature};
    st.vs = {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS, {reinterpret_cast<const void*>(0x1000), 64}};
    st.mask = {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, 0xff};
    st.flags = {D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_FLAGS, 1};
    st.unknown = {999, 0xdead};
    D3D12_PIPELINE_STATE_STREAM_DESC sd{sizeof st, &st};
    f.rcx = u(&sd);
    ArgHolder<const D3D12_PIPELINE_STATE_STREAM_DESC*, void> hs(&f, 0);
    const D3D12_PIPELINE_STATE_STREAM_DESC* got = hs.get();
    CHECK(got != &sd && got->SizeInBytes == sizeof st && got->pPipelineStateSubobjectStream != &st);
    const Stream* gs = static_cast<const Stream*>(got->pPipelineStateSubobjectStream);
    CHECK(gs->root.v == root);
    CHECK(gs->vs.v.BytecodeLength == 64 && gs->vs.v.pShaderBytecode == reinterpret_cast<const void*>(0x1000));
    CHECK(gs->mask.v == 0xff && gs->flags.v == 1 && gs->unknown.v == 0xdead);
    CHECK(st.root.v != root);   // the guest's stream is untouched

    uint8_t copy[sizeof st];
    std::memcpy(copy, &st, sizeof st);
    CHECK(d3d12::translate_stream(copy, sizeof copy) == 4);   // stops at the unknown type: four subobjects translated

    call(rp, 2);
    CHECK(g_live == 0);
}

void test_stub() {
    // A slot with no translator answers E_NOTIMPL and the proxy stays usable.
    SlotList l;
    InterfaceTraits<ID3D12Device5>::slots<ID3D12Device5>(l);
    FakeResource dummy;  // only for the object lifetime counter
    (void)dummy;
    unsigned idx = ~0u;
    for (unsigned i = 0; i < l.size(); ++i)
        if (std::string(l[i].name) == "ID3D12Device5::CreateStateObject") idx = i;
    CHECK(idx != ~0u);
    gta6rt_guest_frame f{};
    l[idx].frame(&f, nullptr);
    CHECK(static_cast<uint32_t>(f.rax) == 0x80004001u);
    --g_live;
}

// The spec of the real methods: where the object words are, from the signatures in d3d12.h (what d3d12_vulkan's Xbox-ABI proxies
// rely on to turn proxies into host objects before their own code runs and to wrap the objects it makes).
template <class Leaf>
const SlotSpec& spec_for(const char* name) {
    static SlotList list;
    list.clear();
    InterfaceTraits<Leaf>::template slots<Leaf>(list);
    for (const SlotInfo& s : list)
        if (std::string(s.name) == name) return s.spec;
    std::printf("no slot %s\n", name);
    static const SlotSpec none;
    return none;
}

void test_specs() {
    // objects that go in
    CHECK(spec_for<ID3D12Device>("ID3D12Device::CreateRenderTargetView").in_objects == 0x1u);          // (resource, desc, handle)
    CHECK(spec_for<ID3D12Device>("ID3D12Device::CreateUnorderedAccessView").in_objects == 0x3u);       // (resource, counter, desc, handle)
    CHECK(spec_for<ID3D12Device>("ID3D12Device::CreateCommandList").in_objects == 0xcu);               // (node, type, allocator, pso, riid, ppv)
    CHECK(spec_for<ID3D12CommandQueue>("ID3D12CommandQueue::Signal").in_objects == 0x1u);              // (fence, value)
    CHECK(spec_for<ID3D12GraphicsCommandList>("ID3D12GraphicsCommandList::CopyResource").in_objects == 0x3u);
    CHECK(spec_for<ID3D12GraphicsCommandList>("ID3D12GraphicsCommandList::Reset").in_objects == 0x3u);  // (allocator, pso)
    CHECK(spec_for<ID3D12GraphicsCommandList>("ID3D12GraphicsCommandList::SetPipelineState").in_objects == 0x1u);
    CHECK(spec_for<ID3D12Device>("ID3D12Device::CreateConstantBufferView").in_objects == 0u);           // a description and a handle only
    CHECK(spec_for<ID3D12CommandQueue>("ID3D12CommandQueue::ExecuteCommandLists").in_objects == 0u);    // an array: UnwrappedArray's job
    // the object that comes out (REFIID + void**)
    struct Out { const char* name; unsigned arg; };
    const Out outs[] = {{"ID3D12Device::CreateCommandQueue", 2},      {"ID3D12Device::CreateCommandAllocator", 2},
                        {"ID3D12Device::CreateGraphicsPipelineState", 2}, {"ID3D12Device::CreateComputePipelineState", 2},
                        {"ID3D12Device::CreateCommandList", 5},       {"ID3D12Device::CreateDescriptorHeap", 2},
                        {"ID3D12Device::CreateRootSignature", 4},     {"ID3D12Device::CreateCommittedResource", 6},
                        {"ID3D12Device::CreateHeap", 2},              {"ID3D12Device::CreatePlacedResource", 6},
                        {"ID3D12Device::CreateReservedResource", 4},  {"ID3D12Device::CreateFence", 3},
                        {"ID3D12Device::CreateQueryHeap", 2},         {"ID3D12Device::CreateCommandSignature", 3}};
    for (const Out& o : outs) {
        const SlotSpec& sp = spec_for<ID3D12Device>(o.name);
        const bool ok = sp.out_arg == o.arg && sp.out_by_riid;
        CHECK(ok);
        if (!ok) std::printf("  %s: out_arg %u by_riid %d\n", o.name, sp.out_arg, int(sp.out_by_riid));
    }
    CHECK(spec_for<ID3D12Resource>("ID3D12DeviceChild::GetDevice").out_arg == 1);                      // (riid, ppv)
    // the object that comes out as T**
    const SlotSpec& blob = spec_for<ID3D12PipelineState>("ID3D12PipelineState::GetCachedBlob");   // (ID3DBlob**)
    CHECK(blob.out_arg == 0 && !blob.out_by_riid && blob.out_iid && *blob.out_iid == InterfaceTraits<ID3D10Blob>::iid);
    // the tables are generated in the RetVal form: a struct result is argument 0 (`T* GetDesc(T* RetVal)`), so the words never shift
    CHECK(!spec_for<ID3D12Device>("ID3D12Device::GetCustomHeapProperties").hidden_return);
    CHECK(!spec_for<ID3D12Resource>("ID3D12Resource::GetDesc").hidden_return);
    CHECK(spec_for<ID3D12Resource>("ID3D12Resource::GetDesc").in_objects == 0u);
    // IUnknown: nothing
    CHECK(spec_for<ID3D12Device>("IUnknown::QueryInterface").out_arg == SlotSpec::kNone);
}

}  // namespace

int main() {
    test_tables();
    test_fence_and_queue();
    test_struct_return_forms();
    test_barriers();
    test_barrier_groups();
    test_barrier_slot();
    test_pipeline_descs();
    test_stub();
    test_specs();
    std::printf("com_d3d12_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
