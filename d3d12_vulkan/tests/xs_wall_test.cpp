// The arm64 wall, run for real below the title.
//
// On the iPhone the title is translated x86-64 code: every object it is given must be a proxy whose vtable holds guest-callable
// thunks (include/gta6rt/com_proxy.hpp for the objects the COM layer makes, d3d12_xs_device.cpp for the hand-built Xbox-ABI
// ones). Until now nothing had called one: the unit tests call the typed handlers with fabricated frames, and the code is only
// compiled for iPhoneOS. This program makes the device proxy over a fake host ID3D12Device11 and calls its table entries the
// way the title does: by guest address, through the ISA (FEXCore), so the backend builds a Win64 frame, the thunk runs the host
// function, and the answer comes back in rax. The fake host objects record what reached them, which is the point:
//   - a COM-layer proxy that arrives in a description, a stream or an argument must reach the host as the host object;
//   - an object the host made must reach the title as a proxy the title can call;
//   - GetDevice on a host object must give back the device proxy the title already holds;
//   - the frame loop of a title (SetFrameIntervalX, ScheduleFrameEventX, WaitFrameEventX: device slots 78 to 80) must reach the
//     presentation the proxy is given, here a FramePacer on a clock that only moves when the test says so, so the frames the title is
//     released for in a second can be counted: 60 for a title that asks for 60, and 30 once the 30 fps floor is on.
//
//   - the command objects of a frame: an allocator, a list made over it, commands recorded through the list's console slots, a
//     queue, the list submitted to it and a fence signalled: each must reach the host as the host object;
//   - PresentX (queue slot 30, or 32 on the newer layout) must hand the presentation a copy of the planes whose resources are the
//     host's, never the proxies the title holds (the presentation is host code that calls methods on them);
//   - the device's questions (CheckFeatureSupport, GetResourceAllocationInfo, GetCustomHeapProperties: the structs come back through the
//     buffer in the order the title calls them), the queue's other calls (Wait, the markers, the timestamp frequency the title reads from
//     slot 18, two lists in one submission) and the resource's own Map, Unmap, WriteToSubresource, ReadFromSubresource and
//     GetHeapProperties;
//   - the newer queue layout the retail title is measured on (Signal 16, Wait 17, frequency 18, SignalX 25, PresentX 32), on a device
//     proxy of its own, because the proxy keeps the layout it found out in the device.
//
// No GPU and no title: the fakes are the generated stubs of d3d12_stubs.h with a few methods filled in. arm64 only: on x86-64
// the table entries are host functions and there is no wall to test. What is only worth knowing, not yet a promise, is printed
// as "info" (a real resource made through slot 27 and presented): it never fails the test, a crash does.
#include <windows.h>
#include <d3d12.h>

#include "d3d12_stubs.h"  // generated: the logging stubs of the D3D12 interfaces (the fakes derive from them)
#include "d3d12_xs_device.h"
#include "frame_pacer.h"
#include "native_pso.h"
#include "register.h"

#include <gta6rt/com_proxy.hpp>
#include <gta6rt/frame_adapter.hpp>
#include <gta6rt/isa.h>
#include <gta6rt/shims.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#if defined(__x86_64__)

int main() {
    std::printf("xs_wall_test: arm64 only (on x86-64 the table entries are host functions)\n");
    return 0;
}

#else

namespace {

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
}
// What is worth knowing but not yet a promise: printed, never counted as a failure.
[[maybe_unused]] void info(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "info (as hoped)    " : "info (NOT as hoped)", what);
    std::fflush(stdout);
}

std::atomic<int> g_alive{0};

// Counts the fake objects alive: one member per fake.
struct Alive {
    Alive() { ++g_alive; }
    ~Alive() { --g_alive; }
};

#define FAKE_IUNKNOWN()                                                                                             \
    std::atomic<ULONG> refs{1};                                                                                     \
    Alive alive_;                                                                                                   \
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }                                                    \
    ULONG STDMETHODCALLTYPE Release() override {                                                                    \
        const ULONG left = --refs;                                                                                  \
        if (!left) delete this;                                                                                     \
        return left;                                                                                                \
    }

// What a title gives an object with ID3D12Object::SetName (slot 6; a UTF-16 string): what the host object was handed.
struct NameSpy {
    unsigned calls = 0;
    std::u16string name;
    void note(LPCWSTR text) {
        ++calls;
        name = text ? std::u16string(text) : std::u16string();
    }
};
#define FAKE_SETNAME()                                         \
    NameSpy names;                                             \
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR text) override { \
        names.note(text);                                      \
        return S_OK;                                           \
    }

bool is_child_iid(REFIID riid) {
    return IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(ID3D12Object)) ||
           IsEqualIID(riid, __uuidof(ID3D12DeviceChild));
}

struct FakeDevice;

// ---- the objects the fake device makes -------------------------------------------------------------------------

struct FakeRoot final : ID3D12RootSignatureStubs {
    FakeDevice* device;
    explicit FakeRoot(FakeDevice* d) : device(d) {}
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12RootSignature))) {
            *out = static_cast<ID3D12RootSignature*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** out) override;
};

struct FakePso final : ID3D12PipelineStateStubs {
    FakeDevice* device;
    explicit FakePso(FakeDevice* d) : device(d) {}
    FAKE_IUNKNOWN()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) ||
            IsEqualIID(riid, __uuidof(ID3D12PipelineState))) {
            *out = static_cast<ID3D12PipelineState*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void** out) override;
};

struct FakeSignature final : ID3D12CommandSignatureStubs {
    FAKE_IUNKNOWN()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) ||
            IsEqualIID(riid, __uuidof(ID3D12CommandSignature))) {
            *out = static_cast<ID3D12CommandSignature*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
};

struct FakeFence final : ID3D12Fence1Stubs {
    std::atomic<UINT64> value;  // the proxy's mirror thread reads it while the test moves it
    UINT64 signaled = 0;
    std::atomic<unsigned> event_calls{0};  // SetEventOnCompletion: the title's call and the mirror's own arming
    std::atomic<UINT64> seen_event_value{0};
    std::atomic<HANDLE> seen_event{nullptr};
    explicit FakeFence(UINT64 initial) : value(initial) {}
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12Fence)) ||
            IsEqualIID(riid, __uuidof(ID3D12Fence1))) {
            *out = static_cast<ID3D12Fence1*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override { return value.load(); }
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64 v, HANDLE event) override {
        seen_event_value = v;
        seen_event = event;
        ++event_calls;
        return S_OK;  // the event is never set: nothing here completes on its own
    }
    HRESULT STDMETHODCALLTYPE Signal(UINT64 v) override {
        signaled = v;
        value = v;
        return S_OK;
    }
};

// A resource, for the plane a title presents and for the views a title writes (nothing here reads its contents). It keeps the description
// the device was asked for, so that a GetDesc that reaches it can be told from one that does not.
constexpr UINT64 kFakeResourceVa = 0x7000000010ull;
struct FakeResource final : ID3D12ResourceStubs {
    D3D12_RESOURCE_DESC desc{};
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    D3D12_RESOURCE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_RESOURCE_DESC* result) override {
        *result = desc;
        return result;
    }
    D3D12_GPU_VIRTUAL_ADDRESS STDMETHODCALLTYPE GetGPUVirtualAddress() override { return kFakeResourceVa; }
    // Map hands out memory of its own (as large as the description says, zeroed pages that are only touched when written): the upload arena of the
    // device proxy maps one buffer per chunk and gives the title pointers into it.
    std::uint8_t* backing = nullptr;
    unsigned maps = 0, unmaps = 0;
    UINT seen_map_sub = ~0u, seen_unmap_sub = ~0u;
    bool seen_map_range_given = true, seen_unmap_range_given = true;
    SIZE_T seen_map_range_begin = 0, seen_map_range_end = 0, seen_unmap_range_begin = 0, seen_unmap_range_end = 0;
    HRESULT STDMETHODCALLTYPE Map(UINT sub, const D3D12_RANGE* range, void** data) override {
        ++maps;
        seen_map_sub = sub;
        seen_map_range_given = range != nullptr;
        if (range) {
            seen_map_range_begin = range->Begin;
            seen_map_range_end = range->End;
        }
        if (!backing) backing = static_cast<std::uint8_t*>(std::calloc(static_cast<std::size_t>(desc.Width), 1));
        if (data) *data = backing;
        return backing ? S_OK : E_OUTOFMEMORY;
    }
    void STDMETHODCALLTYPE Unmap(UINT sub, const D3D12_RANGE* range) override {
        ++unmaps;
        seen_unmap_sub = sub;
        seen_unmap_range_given = range != nullptr;
        if (range) {
            seen_unmap_range_begin = range->Begin;
            seen_unmap_range_end = range->End;
        }
    }
    // WriteToSubresource has five arguments (the last two travel on the stack), ReadFromSubresource five with the pointer first, and
    // GetHeapProperties two out pointers.
    unsigned writes = 0, reads = 0;
    UINT seen_write_sub = ~0u, seen_write_row = 0, seen_write_depth = 0, seen_read_row = 0, seen_read_depth = 0, seen_read_sub = ~0u;
    bool seen_write_box_given = false, seen_read_box_given = false;
    D3D12_BOX seen_write_box{}, seen_read_box{};
    const void* seen_write_src = nullptr;
    void* seen_read_dst = nullptr;
    HRESULT STDMETHODCALLTYPE WriteToSubresource(UINT sub, const D3D12_BOX* box, const void* src, UINT row, UINT depth) override {
        ++writes;
        seen_write_sub = sub;
        seen_write_box_given = box != nullptr;
        if (box) seen_write_box = *box;
        seen_write_src = src;
        seen_write_row = row;
        seen_write_depth = depth;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReadFromSubresource(void* dst, UINT row, UINT depth, UINT sub, const D3D12_BOX* box) override {
        ++reads;
        seen_read_dst = dst;
        seen_read_row = row;
        seen_read_depth = depth;
        seen_read_sub = sub;
        seen_read_box_given = box != nullptr;
        if (box) seen_read_box = *box;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetHeapProperties(D3D12_HEAP_PROPERTIES* props, D3D12_HEAP_FLAGS* flags) override {
        if (props) {
            *props = {};
            props->Type = D3D12_HEAP_TYPE_UPLOAD;
            props->CreationNodeMask = 1;
            props->VisibleNodeMask = 1;
        }
        if (flags) *flags = D3D12_HEAP_FLAG_SHARED;
        return S_OK;
    }
    ~FakeResource() { std::free(backing); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12Resource))) {
            *out = static_cast<ID3D12Resource*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
};

// A descriptor heap: what the heap proxy of device slot 14 wraps. Its CPU and GPU starts are values of the test's own (low numbers, nowhere
// near memory a title could hold), so that what the title is told and what the host later sees can be compared.
constexpr DWORD kFakeLuidLow = 0x11223344;
constexpr LONG kFakeLuidHigh = 0x55;
constexpr SIZE_T kFakeCpuStart = 0x1000;
constexpr UINT64 kFakeGpuStart = 0x2000;
constexpr UINT kFakeDescriptorSize = 32;

struct FakeHeap final : ID3D12DescriptorHeapStubs {
    D3D12_DESCRIPTOR_HEAP_DESC desc;
    explicit FakeHeap(const D3D12_DESCRIPTOR_HEAP_DESC& d) : desc(d) {}
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12DescriptorHeap))) {
            *out = static_cast<ID3D12DescriptorHeap*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    // The PC methods return their structs through a hidden pointer (the header of this build is the RetVal form).
    D3D12_DESCRIPTOR_HEAP_DESC* STDMETHODCALLTYPE GetDesc(D3D12_DESCRIPTOR_HEAP_DESC* result) override {
        *result = desc;
        return result;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE* STDMETHODCALLTYPE GetCPUDescriptorHandleForHeapStart(D3D12_CPU_DESCRIPTOR_HANDLE* result) override {
        result->ptr = kFakeCpuStart;
        return result;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE* STDMETHODCALLTYPE GetGPUDescriptorHandleForHeapStart(D3D12_GPU_DESCRIPTOR_HANDLE* result) override {
        result->ptr = kFakeGpuStart;
        return result;
    }
};

// A query heap, what the title's list slots BeginQuery, EndQuery and ResolveQueryData name.
struct FakeQueryHeap final : ID3D12QueryHeapStubs {
    D3D12_QUERY_HEAP_DESC desc;
    explicit FakeQueryHeap(const D3D12_QUERY_HEAP_DESC& d) : desc(d) {}
    FAKE_IUNKNOWN()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12QueryHeap))) {
            *out = static_cast<ID3D12QueryHeap*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
};

// The command objects of a frame: an allocator, a list, a queue.

struct FakeAllocator final : ID3D12CommandAllocatorStubs {
    unsigned resets = 0;
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        // The tag is what makes the device proxy wrap an allocator (the Vulkan layer's allocator answers it with its implementation,
        // a pointer that starts with the IUnknown chain).
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12CommandAllocator)) ||
            IsEqualIID(riid, rt::d3d12_xs::kLeonidaCommandAllocatorTag)) {
            *out = static_cast<ID3D12CommandAllocator*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        ++resets;
        return S_OK;
    }
};

struct FakeList final : ID3D12GraphicsCommandList8Stubs {
    unsigned closes = 0;
    unsigned resets = 0;
    ID3D12CommandAllocator* reset_allocator = nullptr;
    ID3D12PipelineState* reset_pso = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12RootSignature* graphics_root = nullptr;
    UINT draw_vertices = 0, draw_instances = 0, draw_first = 0, draw_first_instance = 0;
    // Barrier (the enhanced barriers): what the host list was given. The arrays the call carries are only valid during it, so the
    // values are read here.
    unsigned barrier_calls = 0;
    UINT32 barrier_group_count = 0;
    const D3D12_BARRIER_GROUP* barrier_groups = nullptr;
    int barrier_types[4] = {};
    ID3D12Resource* barrier_texture_resource = nullptr;
    ID3D12Resource* barrier_buffer_resource = nullptr;
    D3D12_BARRIER_LAYOUT barrier_layout_after = D3D12_BARRIER_LAYOUT_UNDEFINED;
    UINT64 barrier_buffer_size = 0;
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        const bool list_iid =
            is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12CommandList)) || IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList)) ||
            IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList1)) || IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList2)) ||
            IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList3)) || IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList4)) ||
            IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList5)) || IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList6)) ||
            IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList7)) || IsEqualIID(riid, __uuidof(ID3D12GraphicsCommandList8));
        if (list_iid) {
            *out = static_cast<ID3D12GraphicsCommandList8*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    D3D12_COMMAND_LIST_TYPE STDMETHODCALLTYPE GetType() override { return D3D12_COMMAND_LIST_TYPE_DIRECT; }
    HRESULT STDMETHODCALLTYPE Close() override {
        ++closes;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Reset(ID3D12CommandAllocator* allocator, ID3D12PipelineState* initial) override {
        ++resets;
        reset_allocator = allocator;
        reset_pso = initial;
        return S_OK;
    }
    void STDMETHODCALLTYPE SetPipelineState(ID3D12PipelineState* state) override { pso = state; }
    void STDMETHODCALLTYPE SetGraphicsRootSignature(ID3D12RootSignature* root) override { graphics_root = root; }
    void STDMETHODCALLTYPE DrawInstanced(UINT vertices, UINT instances, UINT first, UINT first_instance) override {
        draw_vertices = vertices;
        draw_instances = instances;
        draw_first = first;
        draw_first_instance = first_instance;
    }
    // OMSetRenderTargets and ClearDepthStencilView: what the host list was given (the clear's depth is a float, the title's XMM3).
    unsigned set_targets_calls = 0;
    UINT seen_target_count = 0;
    SIZE_T seen_targets[2] = {};
    BOOL seen_targets_single = TRUE;
    SIZE_T seen_target_dsv = 0;
    unsigned clear_dsv_calls = 0;
    SIZE_T seen_clear_dsv = 0;
    UINT seen_clear_flags = 0;
    FLOAT seen_clear_depth = -1.0f;
    UINT seen_clear_stencil = 0;
    UINT seen_clear_rect_count = 0;
    LONG seen_clear_rect_right = 0;
    void STDMETHODCALLTYPE OMSetRenderTargets(UINT count, const D3D12_CPU_DESCRIPTOR_HANDLE* rtvs, BOOL single,
                                              const D3D12_CPU_DESCRIPTOR_HANDLE* dsv) override {
        ++set_targets_calls;
        seen_target_count = count;
        seen_targets_single = single;
        for (UINT i = 0; rtvs && i < count && i < 2; ++i) seen_targets[i] = rtvs[i].ptr;
        seen_target_dsv = dsv ? dsv->ptr : 0;
    }
    void STDMETHODCALLTYPE ClearDepthStencilView(D3D12_CPU_DESCRIPTOR_HANDLE dsv, D3D12_CLEAR_FLAGS flags, FLOAT depth, UINT8 stencil,
                                                 UINT rect_count, const D3D12_RECT* rects) override {
        ++clear_dsv_calls;
        seen_clear_dsv = dsv.ptr;
        seen_clear_flags = static_cast<UINT>(flags);
        seen_clear_depth = depth;
        seen_clear_stencil = stencil;
        seen_clear_rect_count = rect_count;
        seen_clear_rect_right = rects && rect_count ? rects[0].right : 0;
    }
    // SetDescriptorHeaps and SetGraphicsRootDescriptorTable: what the host list was given.
    unsigned set_heaps_calls = 0;
    UINT seen_heap_count = 0;
    ID3D12DescriptorHeap* seen_heaps[4] = {};
    unsigned table_calls = 0;
    UINT seen_table_index = ~0u;
    UINT64 seen_table_base = 0;
    void STDMETHODCALLTYPE SetDescriptorHeaps(UINT count, ID3D12DescriptorHeap* const* heaps) override {
        ++set_heaps_calls;
        seen_heap_count = count;
        for (UINT i = 0; heaps && i < count && i < 4; ++i) seen_heaps[i] = heaps[i];
    }
    void STDMETHODCALLTYPE SetGraphicsRootDescriptorTable(UINT index, D3D12_GPU_DESCRIPTOR_HANDLE base) override {
        ++table_calls;
        seen_table_index = index;
        seen_table_base = base.ptr;
    }
    void STDMETHODCALLTYPE Barrier(UINT32 count, const D3D12_BARRIER_GROUP* groups) override {
        ++barrier_calls;
        barrier_group_count = count;
        barrier_groups = groups;
        for (UINT32 i = 0; groups && i < count && i < 4; ++i) {
            barrier_types[i] = groups[i].Type;
            if (groups[i].Type == D3D12_BARRIER_TYPE_TEXTURE && groups[i].NumBarriers && groups[i].pTextureBarriers) {
                barrier_texture_resource = groups[i].pTextureBarriers[0].pResource;
                barrier_layout_after = groups[i].pTextureBarriers[0].LayoutAfter;
            } else if (groups[i].Type == D3D12_BARRIER_TYPE_BUFFER && groups[i].NumBarriers && groups[i].pBufferBarriers) {
                barrier_buffer_resource = groups[i].pBufferBarriers[0].pResource;
                barrier_buffer_size = groups[i].pBufferBarriers[0].Size;
            }
        }
    }
    // The commands that move data or order access (PC slots 14 to 17, 26 and 59): what the host list was given. The structs and arrays
    // a call carries are only valid during it, so the values are read here.
    unsigned dispatch_calls = 0;
    UINT dispatch_x = 0, dispatch_y = 0, dispatch_z = 0;
    unsigned copy_buffer_calls = 0;
    ID3D12Resource* copy_buffer_dst = nullptr;
    ID3D12Resource* copy_buffer_src = nullptr;
    UINT64 copy_buffer_dst_offset = 0, copy_buffer_src_offset = 0, copy_buffer_bytes = 0;
    unsigned copy_resource_calls = 0;
    ID3D12Resource* copy_resource_dst = nullptr;
    ID3D12Resource* copy_resource_src = nullptr;
    unsigned copy_texture_calls = 0;
    const D3D12_TEXTURE_COPY_LOCATION* copy_texture_dst_ptr = nullptr;  // the pointer itself: the title's own struct must not be it
    const D3D12_TEXTURE_COPY_LOCATION* copy_texture_src_ptr = nullptr;
    ID3D12Resource* copy_texture_dst = nullptr;
    ID3D12Resource* copy_texture_src = nullptr;
    int copy_texture_dst_type = -1, copy_texture_src_type = -1;
    UINT copy_texture_dst_subresource = ~0u;
    UINT64 copy_texture_src_offset = 0;
    UINT copy_texture_src_row_pitch = 0;
    UINT copy_texture_x = 0, copy_texture_y = 0, copy_texture_z = 0;
    LONG copy_texture_box_right = -1;
    unsigned legacy_barrier_calls = 0;
    UINT legacy_barrier_count = 0;
    const D3D12_RESOURCE_BARRIER* legacy_barrier_array = nullptr;
    struct LegacyBarrier {
        int type = -1;
        ID3D12Resource* resource = nullptr;        // a transition's or a UAV barrier's, an aliasing barrier's "before"
        ID3D12Resource* after_resource = nullptr;  // an aliasing barrier's "after"
        UINT subresource = 0;
        UINT before = 0, after = 0;
    } legacy_barriers[4];
    unsigned indirect_calls = 0;
    ID3D12CommandSignature* indirect_signature = nullptr;
    UINT indirect_max = 0;
    ID3D12Resource* indirect_args = nullptr;
    ID3D12Resource* indirect_count = nullptr;
    UINT64 indirect_args_offset = 0, indirect_count_offset = 0;
    void STDMETHODCALLTYPE Dispatch(UINT x, UINT y, UINT z) override {
        ++dispatch_calls;
        dispatch_x = x;
        dispatch_y = y;
        dispatch_z = z;
    }
    void STDMETHODCALLTYPE CopyBufferRegion(ID3D12Resource* dst, UINT64 dst_offset, ID3D12Resource* src, UINT64 src_offset,
                                            UINT64 bytes) override {
        ++copy_buffer_calls;
        copy_buffer_dst = dst;
        copy_buffer_dst_offset = dst_offset;
        copy_buffer_src = src;
        copy_buffer_src_offset = src_offset;
        copy_buffer_bytes = bytes;
    }
    void STDMETHODCALLTYPE CopyResource(ID3D12Resource* dst, ID3D12Resource* src) override {
        ++copy_resource_calls;
        copy_resource_dst = dst;
        copy_resource_src = src;
    }
    void STDMETHODCALLTYPE CopyTextureRegion(const D3D12_TEXTURE_COPY_LOCATION* dst, UINT x, UINT y, UINT z,
                                             const D3D12_TEXTURE_COPY_LOCATION* src, const D3D12_BOX* box) override {
        ++copy_texture_calls;
        copy_texture_dst_ptr = dst;
        copy_texture_src_ptr = src;
        if (dst) {
            copy_texture_dst = dst->pResource;
            copy_texture_dst_type = dst->Type;
            if (dst->Type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX) copy_texture_dst_subresource = dst->SubresourceIndex;
        }
        if (src) {
            copy_texture_src = src->pResource;
            copy_texture_src_type = src->Type;
            if (src->Type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT) {
                copy_texture_src_offset = src->PlacedFootprint.Offset;
                copy_texture_src_row_pitch = src->PlacedFootprint.Footprint.RowPitch;
            }
        }
        copy_texture_x = x;
        copy_texture_y = y;
        copy_texture_z = z;
        copy_texture_box_right = box ? static_cast<LONG>(box->right) : -1;
    }
    void STDMETHODCALLTYPE ResourceBarrier(UINT count, const D3D12_RESOURCE_BARRIER* barriers) override {
        ++legacy_barrier_calls;
        legacy_barrier_count = count;
        legacy_barrier_array = barriers;
        for (UINT i = 0; barriers && i < count && i < 4; ++i) {
            LegacyBarrier& out = legacy_barriers[i];
            out.type = barriers[i].Type;
            if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION) {
                out.resource = barriers[i].Transition.pResource;
                out.subresource = barriers[i].Transition.Subresource;
                out.before = barriers[i].Transition.StateBefore;
                out.after = barriers[i].Transition.StateAfter;
            } else if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING) {
                out.resource = barriers[i].Aliasing.pResourceBefore;
                out.after_resource = barriers[i].Aliasing.pResourceAfter;
            } else if (barriers[i].Type == D3D12_RESOURCE_BARRIER_TYPE_UAV) {
                out.resource = barriers[i].UAV.pResource;
            }
        }
    }
    void STDMETHODCALLTYPE ExecuteIndirect(ID3D12CommandSignature* signature, UINT max, ID3D12Resource* args, UINT64 args_offset,
                                           ID3D12Resource* count, UINT64 count_offset) override {
        ++indirect_calls;
        indirect_signature = signature;
        indirect_max = max;
        indirect_args = args;
        indirect_args_offset = args_offset;
        indirect_count = count;
        indirect_count_offset = count_offset;
    }
    // The state a list is given between its draws, the root bindings and the clears (PC slots 13, 20 to 24, 34, 36 to 45, 48 to 50): what the
    // host list was given. The structs and arrays a call carries are only valid during it, so the values are read here; the pointers are kept to
    // tell a copy from the title's own.
    unsigned draw_indexed_calls = 0;
    UINT seen_di_count = 0, seen_di_instances = 0, seen_di_first_index = 0, seen_di_first_instance = 0;
    INT seen_di_base_vertex = 0;
    unsigned topology_calls = 0;
    int seen_topology = -1;
    unsigned viewport_calls = 0;
    UINT seen_viewport_count = 0;
    D3D12_VIEWPORT seen_viewports[2] = {};
    unsigned scissor_calls = 0;
    UINT seen_scissor_count = 0;
    D3D12_RECT seen_scissors[2] = {};
    unsigned blend_calls = 0;
    bool seen_blend_null = false;
    FLOAT seen_blend[4] = {};
    unsigned stencil_ref_calls = 0;
    UINT seen_stencil_ref = ~0u;
    unsigned root_constant_calls = 0;
    UINT seen_root_constant_index = ~0u, seen_root_constant_value = 0, seen_root_constant_offset = ~0u;
    unsigned root_constants_calls = 0;
    UINT seen_root_constants_index = ~0u, seen_root_constants_count = 0, seen_root_constants_offset = ~0u;
    UINT seen_root_constants[4] = {};
    struct RootVa {  // the six root descriptor setters, PC 37 to 42: constant buffer, shader resource and unordered access view, compute first
        unsigned calls = 0;
        UINT index = ~0u;
        UINT64 va = 0;
    } root_va[6];
    unsigned index_buffer_calls = 0;
    const D3D12_INDEX_BUFFER_VIEW* seen_index_view_ptr = nullptr;
    bool seen_index_view_null = false;
    D3D12_INDEX_BUFFER_VIEW seen_index_view{};
    unsigned vertex_buffer_calls = 0;
    UINT seen_vb_start = ~0u, seen_vb_count = 0;
    const D3D12_VERTEX_BUFFER_VIEW* seen_vb_ptr = nullptr;
    D3D12_VERTEX_BUFFER_VIEW seen_vb[2] = {};
    unsigned stream_target_calls = 0;
    UINT seen_so_start = ~0u, seen_so_count = 0;
    const D3D12_STREAM_OUTPUT_BUFFER_VIEW* seen_so_ptr = nullptr;
    D3D12_STREAM_OUTPUT_BUFFER_VIEW seen_so{};
    unsigned clear_rtv_calls = 0;
    SIZE_T seen_clear_rtv = 0;
    FLOAT seen_clear_rtv_color[4] = {};
    UINT seen_clear_rtv_rect_count = 0;
    LONG seen_clear_rtv_rect_bottom = 0;
    unsigned clear_uav_calls = 0;
    bool seen_clear_uav_float = false;
    UINT64 seen_clear_uav_gpu = 0;
    SIZE_T seen_clear_uav_cpu = 0;
    ID3D12Resource* seen_clear_uav_resource = nullptr;
    UINT seen_clear_uav_values[4] = {};
    UINT seen_clear_uav_rect_count = 0;
    void STDMETHODCALLTYPE DrawIndexedInstanced(UINT count, UINT instances, UINT first_index, INT base_vertex, UINT first_instance) override {
        ++draw_indexed_calls;
        seen_di_count = count;
        seen_di_instances = instances;
        seen_di_first_index = first_index;
        seen_di_base_vertex = base_vertex;
        seen_di_first_instance = first_instance;
    }
    void STDMETHODCALLTYPE IASetPrimitiveTopology(D3D12_PRIMITIVE_TOPOLOGY topology) override {
        ++topology_calls;
        seen_topology = static_cast<int>(topology);
    }
    void STDMETHODCALLTYPE RSSetViewports(UINT count, const D3D12_VIEWPORT* viewports) override {
        ++viewport_calls;
        seen_viewport_count = count;
        for (UINT i = 0; viewports && i < count && i < 2; ++i) seen_viewports[i] = viewports[i];
    }
    void STDMETHODCALLTYPE RSSetScissorRects(UINT count, const D3D12_RECT* rects) override {
        ++scissor_calls;
        seen_scissor_count = count;
        for (UINT i = 0; rects && i < count && i < 2; ++i) seen_scissors[i] = rects[i];
    }
    void STDMETHODCALLTYPE OMSetBlendFactor(const FLOAT factor[4]) override {
        ++blend_calls;
        seen_blend_null = factor == nullptr;
        for (int i = 0; factor && i < 4; ++i) seen_blend[i] = factor[i];
    }
    void STDMETHODCALLTYPE OMSetStencilRef(UINT ref) override {
        ++stencil_ref_calls;
        seen_stencil_ref = ref;
    }
    void STDMETHODCALLTYPE SetGraphicsRoot32BitConstant(UINT index, UINT value, UINT offset) override {
        ++root_constant_calls;
        seen_root_constant_index = index;
        seen_root_constant_value = value;
        seen_root_constant_offset = offset;
    }
    void STDMETHODCALLTYPE SetGraphicsRoot32BitConstants(UINT index, UINT count, const void* data, UINT offset) override {
        ++root_constants_calls;
        seen_root_constants_index = index;
        seen_root_constants_count = count;
        seen_root_constants_offset = offset;
        for (UINT i = 0; data && i < count && i < 4; ++i) seen_root_constants[i] = static_cast<const UINT*>(data)[i];
    }
    void note_root_va(unsigned which, UINT index, UINT64 va) {
        ++root_va[which].calls;
        root_va[which].index = index;
        root_va[which].va = va;
    }
    void STDMETHODCALLTYPE SetComputeRootConstantBufferView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(0, index, va); }
    void STDMETHODCALLTYPE SetGraphicsRootConstantBufferView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(1, index, va); }
    void STDMETHODCALLTYPE SetComputeRootShaderResourceView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(2, index, va); }
    void STDMETHODCALLTYPE SetGraphicsRootShaderResourceView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(3, index, va); }
    void STDMETHODCALLTYPE SetComputeRootUnorderedAccessView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(4, index, va); }
    void STDMETHODCALLTYPE SetGraphicsRootUnorderedAccessView(UINT index, D3D12_GPU_VIRTUAL_ADDRESS va) override { note_root_va(5, index, va); }
    void STDMETHODCALLTYPE IASetIndexBuffer(const D3D12_INDEX_BUFFER_VIEW* view) override {
        ++index_buffer_calls;
        seen_index_view_ptr = view;
        seen_index_view_null = view == nullptr;
        if (view) seen_index_view = *view;
    }
    void STDMETHODCALLTYPE IASetVertexBuffers(UINT start, UINT count, const D3D12_VERTEX_BUFFER_VIEW* views) override {
        ++vertex_buffer_calls;
        seen_vb_start = start;
        seen_vb_count = count;
        seen_vb_ptr = views;
        for (UINT i = 0; views && i < count && i < 2; ++i) seen_vb[i] = views[i];
    }
    void STDMETHODCALLTYPE SOSetTargets(UINT start, UINT count, const D3D12_STREAM_OUTPUT_BUFFER_VIEW* views) override {
        ++stream_target_calls;
        seen_so_start = start;
        seen_so_count = count;
        seen_so_ptr = views;
        if (views && count) seen_so = views[0];
    }
    void STDMETHODCALLTYPE ClearRenderTargetView(D3D12_CPU_DESCRIPTOR_HANDLE rtv, const FLOAT color[4], UINT rect_count,
                                                 const D3D12_RECT* rects) override {
        ++clear_rtv_calls;
        seen_clear_rtv = rtv.ptr;
        for (int i = 0; color && i < 4; ++i) seen_clear_rtv_color[i] = color[i];
        seen_clear_rtv_rect_count = rect_count;
        seen_clear_rtv_rect_bottom = rects && rect_count ? rects[0].bottom : 0;
    }
    void note_clear_uav(bool is_float, D3D12_GPU_DESCRIPTOR_HANDLE gpu, D3D12_CPU_DESCRIPTOR_HANDLE cpu, ID3D12Resource* resource,
                        const void* values, UINT rect_count) {
        ++clear_uav_calls;
        seen_clear_uav_float = is_float;
        seen_clear_uav_gpu = gpu.ptr;
        seen_clear_uav_cpu = cpu.ptr;
        seen_clear_uav_resource = resource;
        if (values) std::memcpy(seen_clear_uav_values, values, sizeof(seen_clear_uav_values));
        seen_clear_uav_rect_count = rect_count;
    }
    void STDMETHODCALLTYPE ClearUnorderedAccessViewUint(D3D12_GPU_DESCRIPTOR_HANDLE gpu, D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                                        ID3D12Resource* resource, const UINT values[4], UINT rect_count,
                                                        const D3D12_RECT*) override {
        note_clear_uav(false, gpu, cpu, resource, values, rect_count);
    }
    void STDMETHODCALLTYPE ClearUnorderedAccessViewFloat(D3D12_GPU_DESCRIPTOR_HANDLE gpu, D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                                         ID3D12Resource* resource, const FLOAT values[4], UINT rect_count,
                                                         const D3D12_RECT*) override {
        note_clear_uav(true, gpu, cpu, resource, values, rect_count);
    }
    // Queries, predication, discard, the multisample resolve and the bundle (PC slots 19, 27, 51 to 55).
    unsigned begin_query_calls = 0, end_query_calls = 0, resolve_query_calls = 0;
    ID3D12QueryHeap* seen_begin_heap = nullptr;
    int seen_begin_type = -1;
    UINT seen_begin_index = ~0u;
    ID3D12QueryHeap* seen_end_heap = nullptr;
    int seen_end_type = -1;
    UINT seen_end_index = ~0u;
    ID3D12QueryHeap* seen_resolve_heap = nullptr;
    int seen_resolve_type = -1;
    UINT seen_resolve_start = ~0u, seen_resolve_count = 0;
    ID3D12Resource* seen_resolve_dest = nullptr;
    UINT64 seen_resolve_offset = 0;
    unsigned predication_calls = 0;
    ID3D12Resource* seen_predication_buffer = nullptr;
    UINT64 seen_predication_offset = 0;
    int seen_predication_op = -1;
    unsigned discard_calls = 0;
    ID3D12Resource* seen_discard_resource = nullptr;
    bool seen_discard_region_given = false;
    UINT seen_discard_rects = 0;
    unsigned resolve_sub_calls = 0;
    ID3D12Resource* seen_resolve_sub_dst = nullptr;
    ID3D12Resource* seen_resolve_sub_src = nullptr;
    UINT seen_resolve_sub_dst_index = ~0u, seen_resolve_sub_src_index = ~0u;
    int seen_resolve_sub_format = -1;
    unsigned bundle_calls = 0;
    ID3D12GraphicsCommandList* seen_bundle = nullptr;
    void STDMETHODCALLTYPE BeginQuery(ID3D12QueryHeap* heap, D3D12_QUERY_TYPE type, UINT index) override {
        ++begin_query_calls;
        seen_begin_heap = heap;
        seen_begin_type = static_cast<int>(type);
        seen_begin_index = index;
    }
    void STDMETHODCALLTYPE EndQuery(ID3D12QueryHeap* heap, D3D12_QUERY_TYPE type, UINT index) override {
        ++end_query_calls;
        seen_end_heap = heap;
        seen_end_type = static_cast<int>(type);
        seen_end_index = index;
    }
    void STDMETHODCALLTYPE ResolveQueryData(ID3D12QueryHeap* heap, D3D12_QUERY_TYPE type, UINT start, UINT count, ID3D12Resource* dest,
                                            UINT64 offset) override {
        ++resolve_query_calls;
        seen_resolve_heap = heap;
        seen_resolve_type = static_cast<int>(type);
        seen_resolve_start = start;
        seen_resolve_count = count;
        seen_resolve_dest = dest;
        seen_resolve_offset = offset;
    }
    void STDMETHODCALLTYPE SetPredication(ID3D12Resource* buffer, UINT64 offset, D3D12_PREDICATION_OP op) override {
        ++predication_calls;
        seen_predication_buffer = buffer;
        seen_predication_offset = offset;
        seen_predication_op = static_cast<int>(op);
    }
    void STDMETHODCALLTYPE DiscardResource(ID3D12Resource* resource, const D3D12_DISCARD_REGION* region) override {
        ++discard_calls;
        seen_discard_resource = resource;
        seen_discard_region_given = region != nullptr;
        seen_discard_rects = region ? region->NumRects : 0;
    }
    void STDMETHODCALLTYPE ResolveSubresource(ID3D12Resource* dst, UINT dst_index, ID3D12Resource* src, UINT src_index,
                                              DXGI_FORMAT format) override {
        ++resolve_sub_calls;
        seen_resolve_sub_dst = dst;
        seen_resolve_sub_src = src;
        seen_resolve_sub_dst_index = dst_index;
        seen_resolve_sub_src_index = src_index;
        seen_resolve_sub_format = static_cast<int>(format);
    }
    void STDMETHODCALLTYPE ExecuteBundle(ID3D12GraphicsCommandList* bundle) override {
        ++bundle_calls;
        seen_bundle = bundle;
    }
    // The compute side of the root bindings, ClearState, CopyTiles and EndEvent: what the host list was given.
    ID3D12RootSignature* compute_root = nullptr;
    unsigned compute_table_calls = 0, compute_constant_calls = 0, compute_constants_calls = 0;
    UINT seen_compute_table_index = ~0u;
    UINT64 seen_compute_table_base = 0;
    UINT seen_compute_constant_index = ~0u, seen_compute_constant_value = 0, seen_compute_constant_offset = ~0u;
    UINT seen_compute_constants_index = ~0u, seen_compute_constants_count = 0, seen_compute_constants_offset = ~0u;
    UINT seen_compute_constants[3] = {};
    unsigned clear_state_calls = 0, copy_tiles_calls = 0, end_event_calls = 0;
    ID3D12PipelineState* seen_clear_state_pso = nullptr;
    ID3D12Resource* seen_tiles_resource = nullptr;
    ID3D12Resource* seen_tiles_buffer = nullptr;
    D3D12_TILED_RESOURCE_COORDINATE seen_tiles_start{};
    D3D12_TILE_REGION_SIZE seen_tiles_size{};
    UINT64 seen_tiles_offset = 0;
    UINT seen_tiles_flags = ~0u;
    void STDMETHODCALLTYPE SetComputeRootSignature(ID3D12RootSignature* root) override { compute_root = root; }
    void STDMETHODCALLTYPE SetComputeRootDescriptorTable(UINT index, D3D12_GPU_DESCRIPTOR_HANDLE base) override {
        ++compute_table_calls;
        seen_compute_table_index = index;
        seen_compute_table_base = base.ptr;
    }
    void STDMETHODCALLTYPE SetComputeRoot32BitConstant(UINT index, UINT value, UINT offset) override {
        ++compute_constant_calls;
        seen_compute_constant_index = index;
        seen_compute_constant_value = value;
        seen_compute_constant_offset = offset;
    }
    void STDMETHODCALLTYPE SetComputeRoot32BitConstants(UINT index, UINT count, const void* data, UINT offset) override {
        ++compute_constants_calls;
        seen_compute_constants_index = index;
        seen_compute_constants_count = count;
        seen_compute_constants_offset = offset;
        for (UINT i = 0; data && i < count && i < 3; ++i) seen_compute_constants[i] = static_cast<const UINT*>(data)[i];
    }
    void STDMETHODCALLTYPE ClearState(ID3D12PipelineState* pso) override {
        ++clear_state_calls;
        seen_clear_state_pso = pso;
    }
    void STDMETHODCALLTYPE CopyTiles(ID3D12Resource* tiled, const D3D12_TILED_RESOURCE_COORDINATE* start, const D3D12_TILE_REGION_SIZE* size,
                                     ID3D12Resource* buffer, UINT64 offset, D3D12_TILE_COPY_FLAGS flags) override {
        ++copy_tiles_calls;
        seen_tiles_resource = tiled;
        seen_tiles_buffer = buffer;
        if (start) seen_tiles_start = *start;
        if (size) seen_tiles_size = *size;
        seen_tiles_offset = offset;
        seen_tiles_flags = static_cast<UINT>(flags);
    }
    void STDMETHODCALLTYPE EndEvent() override { ++end_event_calls; }
};

struct FakeQueue final : ID3D12CommandQueueStubs {
    unsigned executes = 0;
    UINT executed_count = 0;
    ID3D12CommandList* executed_first = nullptr;
    ID3D12CommandList* executed_lists[3] = {};
    ID3D12Fence* signaled_fence = nullptr;
    UINT64 signaled_value = 0;
    unsigned signals = 0, waits = 0;
    ID3D12Fence* waited_fence = nullptr;
    UINT64 waited_value = 0;
    unsigned markers = 0, begin_events = 0, end_events = 0;
    UINT seen_marker_metadata = 0, seen_marker_size = 0, seen_event_metadata = 0;
    const void* seen_marker_data = nullptr;
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        if (is_child_iid(riid) || IsEqualIID(riid, __uuidof(ID3D12Pageable)) || IsEqualIID(riid, __uuidof(ID3D12CommandQueue))) {
            *out = static_cast<ID3D12CommandQueue*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    void STDMETHODCALLTYPE ExecuteCommandLists(UINT count, ID3D12CommandList* const* lists) override {
        ++executes;
        executed_count = count;
        executed_first = count && lists ? lists[0] : nullptr;
        for (UINT i = 0; i < 3; ++i) executed_lists[i] = lists && i < count ? lists[i] : nullptr;
    }
    HRESULT STDMETHODCALLTYPE Signal(ID3D12Fence* fence, UINT64 value) override {
        ++signals;
        signaled_fence = fence;
        signaled_value = value;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Wait(ID3D12Fence* fence, UINT64 value) override {
        ++waits;
        waited_fence = fence;
        waited_value = value;
        return S_OK;
    }
    // The debug markers (slots 11 to 13 in both layouts), the timestamp frequency the retail title reads every frame, the calibration and GetDesc.
    void STDMETHODCALLTYPE SetMarker(UINT metadata, const void* data, UINT size) override {
        ++markers;
        seen_marker_metadata = metadata;
        seen_marker_data = data;
        seen_marker_size = size;
    }
    void STDMETHODCALLTYPE BeginEvent(UINT metadata, const void*, UINT) override {
        ++begin_events;
        seen_event_metadata = metadata;
    }
    void STDMETHODCALLTYPE EndEvent() override { ++end_events; }
    HRESULT STDMETHODCALLTYPE GetTimestampFrequency(UINT64* frequency) override {
        if (frequency) *frequency = 25000000;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetClockCalibration(UINT64* gpu, UINT64* cpu) override {
        if (gpu) *gpu = 111;
        if (cpu) *cpu = 222;
        return S_OK;
    }
    D3D12_COMMAND_QUEUE_DESC* STDMETHODCALLTYPE GetDesc(D3D12_COMMAND_QUEUE_DESC* result) override {
        result->Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
        result->Priority = 100;
        result->Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        result->NodeMask = 1;
        return result;
    }
};

// ---- the device ---------------------------------------------------------------------------------------------------

constexpr std::uintptr_t kUntouched = ~std::uintptr_t{0};
ID3D12RootSignature* untouched() { return reinterpret_cast<ID3D12RootSignature*>(kUntouched); }

struct FakeDevice final : ID3D12Device11Stubs {
    FAKE_IUNKNOWN()
    FAKE_SETNAME()
    FakeRoot* last_root = nullptr;    // not owned: the last root signature made
    FakeFence* last_fence = nullptr;  // not owned
    ID3D12RootSignature* seen_compute_root = untouched();
    ID3D12RootSignature* seen_stream_root = untouched();
    ID3D12RootSignature* seen_signature_root = untouched();
    UINT64 seen_stream_size = 0;
    UINT seen_node_mask = ~0u;
    SIZE_T seen_blob_size = 0;
    FakeAllocator* last_allocator = nullptr;  // not owned: the command objects of a frame
    FakeList* last_list = nullptr;
    FakeQueue* last_queue = nullptr;
    FakeResource* last_resource = nullptr;
    FakeSignature* last_signature = nullptr;         // not owned: the last command signature made
    FakeHeap* last_heap = nullptr;                   // not owned
    unsigned cbv_calls = 0, srv_calls = 0;           // the view creators: what they were given
    SIZE_T seen_cbv_dest = 0, seen_srv_dest = 0;
    UINT seen_cbv_size = 0;
    ID3D12Resource* seen_srv_resource = nullptr;
    // The other view creators (device slots 19 to 22), the descriptor copies (23, 24) and the residency calls (34, 35): what they were given.
    unsigned uav_calls = 0, rtv_calls = 0, dsv_calls = 0, sampler_calls = 0;
    SIZE_T seen_uav_dest = 0, seen_rtv_dest = 0, seen_dsv_dest = 0, seen_sampler_dest = 0;
    ID3D12Resource* seen_uav_resource = nullptr;
    ID3D12Resource* seen_uav_counter = nullptr;
    ID3D12Resource* seen_rtv_resource = nullptr;
    ID3D12Resource* seen_dsv_resource = nullptr;
    bool seen_uav_desc_given = false, seen_rtv_desc_given = false, seen_dsv_desc_given = false;
    DXGI_FORMAT seen_uav_format = DXGI_FORMAT_UNKNOWN, seen_rtv_format = DXGI_FORMAT_UNKNOWN, seen_dsv_format = DXGI_FORMAT_UNKNOWN;
    UINT64 seen_uav_elements = 0;
    UINT seen_rtv_mip = ~0u;
    UINT seen_dsv_flags = 0;
    D3D12_SAMPLER_DESC seen_sampler{};
    unsigned copy_calls = 0, copy_simple_calls = 0;
    UINT seen_copy_dest_ranges = 0, seen_copy_src_ranges = 0;
    SIZE_T seen_copy_dest[2] = {}, seen_copy_src[2] = {};
    UINT seen_copy_dest_sizes[2] = {}, seen_copy_src_sizes[2] = {};
    bool seen_copy_dest_sizes_null = false, seen_copy_src_sizes_null = false;
    int seen_copy_type = -1;
    UINT seen_simple_count = 0;
    SIZE_T seen_simple_dest = 0, seen_simple_src = 0;
    int seen_simple_type = -1;
    unsigned make_resident_calls = 0, evict_calls = 0;
    UINT seen_resident_count = 0, seen_evict_count = 0;
    ID3D12Pageable* seen_resident[2] = {};
    ID3D12Pageable* seen_evicted[2] = {};
    const void* seen_resident_array = nullptr;
    UINT seen_resource_state = ~0u;
    ID3D12CommandAllocator* seen_list_allocator = nullptr;  // what CreateCommandList was given
    ID3D12PipelineState* seen_list_pso = nullptr;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        *out = nullptr;
        const bool device_iid =
            IsEqualIID(riid, __uuidof(ID3D12Device)) || IsEqualIID(riid, __uuidof(ID3D12Device1)) ||
            IsEqualIID(riid, __uuidof(ID3D12Device2)) || IsEqualIID(riid, __uuidof(ID3D12Device3)) ||
            IsEqualIID(riid, __uuidof(ID3D12Device4)) || IsEqualIID(riid, __uuidof(ID3D12Device5)) ||
            IsEqualIID(riid, __uuidof(ID3D12Device6)) || IsEqualIID(riid, __uuidof(ID3D12Device7)) ||
            IsEqualIID(riid, __uuidof(ID3D12Device8)) || IsEqualIID(riid, __uuidof(ID3D12Device9)) ||
            IsEqualIID(riid, __uuidof(ID3D12Device10)) || IsEqualIID(riid, __uuidof(ID3D12Device11));
        if (IsEqualIID(riid, __uuidof(IUnknown)) || IsEqualIID(riid, __uuidof(ID3D12Object)) || device_iid) {
            *out = static_cast<ID3D12Device11*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    UINT STDMETHODCALLTYPE GetNodeCount() override { return 1; }

    HRESULT STDMETHODCALLTYPE CreateRootSignature(UINT node_mask, const void*, SIZE_T size, REFIID riid, void** out) override {
        seen_node_mask = node_mask;
        seen_blob_size = size;
        auto* root = new FakeRoot(this);
        const HRESULT hr = root->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_root = root;
        root->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateFence(UINT64 initial, D3D12_FENCE_FLAGS, REFIID riid, void** out) override {
        auto* fence = new FakeFence(initial);
        const HRESULT hr = fence->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_fence = fence;
        fence->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateComputePipelineState(const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID riid,
                                                         void** out) override {
        seen_compute_root = desc ? desc->pRootSignature : nullptr;
        auto* pso = new FakePso(this);
        const HRESULT hr = pso->QueryInterface(riid, out);
        pso->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreatePipelineState(const D3D12_PIPELINE_STATE_STREAM_DESC* desc, REFIID riid, void** out) override {
        seen_stream_size = desc ? desc->SizeInBytes : 0;
        // The stream of this test starts with the root signature: a type word, then the pointer at +8.
        seen_stream_root = nullptr;
        if (desc && desc->pPipelineStateSubobjectStream && desc->SizeInBytes >= 16)
            std::memcpy(&seen_stream_root, static_cast<const unsigned char*>(desc->pPipelineStateSubobjectStream) + 8,
                        sizeof(void*));
        auto* pso = new FakePso(this);
        const HRESULT hr = pso->QueryInterface(riid, out);
        pso->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateCommandSignature(const D3D12_COMMAND_SIGNATURE_DESC*, ID3D12RootSignature* root, REFIID riid,
                                                     void** out) override {
        seen_signature_root = root;
        auto* signature = new FakeSignature;
        const HRESULT hr = signature->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_signature = signature;
        signature->Release();
        return hr;
    }
    unsigned committed_calls = 0;  // CreateCommittedResource (PC slot 27): what the committed paths of the console's slots asked for
    D3D12_HEAP_TYPE seen_committed_heap_type = D3D12_HEAP_TYPE_CUSTOM;
    bool seen_committed_clear_given = false;
    D3D12_CLEAR_VALUE seen_committed_clear{};
    HRESULT STDMETHODCALLTYPE CreateCommittedResource(const D3D12_HEAP_PROPERTIES* heap, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC* desc,
                                                      D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear, REFIID riid,
                                                      void** out) override {
        ++committed_calls;
        if (heap) seen_committed_heap_type = heap->Type;
        seen_committed_clear_given = clear != nullptr;
        if (clear) seen_committed_clear = *clear;
        seen_resource_state = static_cast<UINT>(state);
        auto* resource = new FakeResource;
        if (desc) resource->desc = *desc;
        const HRESULT hr = resource->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_resource = resource;
        resource->Release();
        return hr;
    }
    LUID* STDMETHODCALLTYPE GetAdapterLuid(LUID* result) override {
        result->LowPart = kFakeLuidLow;
        result->HighPart = kFakeLuidHigh;
        return result;
    }
    // What the title asks the device while it starts: CheckFeatureSupport (slot 13; the proxy marks a console caller's query for the device behind
    // it), GetResourceAllocationInfo (25, sixteen bytes back) and GetCustomHeapProperties (26, twenty bytes back).
    unsigned feature_calls = 0;
    int seen_feature = -1;
    UINT seen_feature_size = 0;
    bool seen_feature_console = false;
    HRESULT STDMETHODCALLTYPE CheckFeatureSupport(D3D12_FEATURE feature, void* data, UINT size) override {
        ++feature_calls;
        seen_feature = static_cast<int>(feature);
        seen_feature_size = size;
        seen_feature_console = rt::d3d12_xs::console_feature_query();
        if (feature == D3D12_FEATURE_FORMAT_INFO && data && size == sizeof(D3D12_FEATURE_DATA_FORMAT_INFO))
            static_cast<D3D12_FEATURE_DATA_FORMAT_INFO*>(data)->PlaneCount = 1;
        if (feature == D3D12_FEATURE_D3D12_OPTIONS && data && size == sizeof(D3D12_FEATURE_DATA_D3D12_OPTIONS))
            static_cast<D3D12_FEATURE_DATA_D3D12_OPTIONS*>(data)->ResourceBindingTier = D3D12_RESOURCE_BINDING_TIER_3;
        return S_OK;
    }
    unsigned alloc_calls = 0;
    UINT seen_alloc_mask = ~0u, seen_alloc_count = 0;
    const D3D12_RESOURCE_DESC* seen_alloc_descs = nullptr;
    D3D12_RESOURCE_DESC seen_alloc_first{}, seen_alloc_second{};
    D3D12_RESOURCE_ALLOCATION_INFO* STDMETHODCALLTYPE GetResourceAllocationInfo(D3D12_RESOURCE_ALLOCATION_INFO* result, UINT mask, UINT count,
                                                                                const D3D12_RESOURCE_DESC* descs) override {
        ++alloc_calls;
        seen_alloc_mask = mask;
        seen_alloc_count = count;
        seen_alloc_descs = descs;
        UINT64 total = 0;
        for (UINT i = 0; descs && i < count; ++i) {
            if (i == 0) seen_alloc_first = descs[i];
            if (i == 1) seen_alloc_second = descs[i];
            total += (descs[i].Width + 0xffff) & ~UINT64{0xffff};  // a buffer: its width in 64 KiB units
        }
        result->SizeInBytes = total;
        result->Alignment = 0x10000;
        return result;
    }
    unsigned heap_props_calls = 0;
    UINT seen_heap_props_node = ~0u;
    int seen_heap_props_type = -1;
    D3D12_HEAP_PROPERTIES* STDMETHODCALLTYPE GetCustomHeapProperties(D3D12_HEAP_PROPERTIES* result, UINT node_mask,
                                                                     D3D12_HEAP_TYPE type) override {
        ++heap_props_calls;
        seen_heap_props_node = node_mask;
        seen_heap_props_type = static_cast<int>(type);
        result->Type = D3D12_HEAP_TYPE_CUSTOM;
        result->CPUPageProperty = type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE : D3D12_CPU_PAGE_PROPERTY_NOT_AVAILABLE;
        result->MemoryPoolPreference = type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_MEMORY_POOL_L0 : D3D12_MEMORY_POOL_L1;
        result->CreationNodeMask = node_mask;
        result->VisibleNodeMask = node_mask;
        return result;
    }
    // ID3D12Device10::CreateCommittedResource3, which device slot 127 of the console reaches: what the host device was asked for.
    unsigned committed3_calls = 0;
    D3D12_HEAP_TYPE seen3_heap_type = D3D12_HEAP_TYPE_CUSTOM;
    D3D12_RESOURCE_DESC1 seen3_desc{};
    UINT seen3_layout = 0;
    bool seen3_clear_given = false;
    D3D12_CLEAR_VALUE seen3_clear{};
    UINT seen3_castable_count = ~0u;
    HRESULT STDMETHODCALLTYPE CreateCommittedResource3(const D3D12_HEAP_PROPERTIES* heap, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC1* desc,
                                                       D3D12_BARRIER_LAYOUT layout, const D3D12_CLEAR_VALUE* clear,
                                                       ID3D12ProtectedResourceSession*, UINT32 castable_count, const DXGI_FORMAT*, REFIID riid,
                                                       void** out) override {
        ++committed3_calls;
        if (heap) seen3_heap_type = heap->Type;
        if (desc) seen3_desc = *desc;
        seen3_layout = static_cast<UINT>(layout);
        seen3_clear_given = clear != nullptr;
        if (clear) seen3_clear = *clear;
        seen3_castable_count = castable_count;
        auto* resource = new FakeResource;
        if (desc) {
            resource->desc.Dimension = desc->Dimension;
            resource->desc.Width = desc->Width;
            resource->desc.Height = desc->Height;
            resource->desc.Format = desc->Format;
        }
        const HRESULT hr = resource->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_resource = resource;
        resource->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateDescriptorHeap(const D3D12_DESCRIPTOR_HEAP_DESC* desc, REFIID riid, void** out) override {
        if (!desc) return E_INVALIDARG;
        auto* heap = new FakeHeap(*desc);
        const HRESULT hr = heap->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_heap = heap;
        heap->Release();
        return hr;
    }
    UINT STDMETHODCALLTYPE GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE) override { return kFakeDescriptorSize; }
    void STDMETHODCALLTYPE CreateConstantBufferView(const D3D12_CONSTANT_BUFFER_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++cbv_calls;
        seen_cbv_dest = dest.ptr;
        seen_cbv_size = desc ? desc->SizeInBytes : 0;
    }
    void STDMETHODCALLTYPE CreateShaderResourceView(ID3D12Resource* resource, const D3D12_SHADER_RESOURCE_VIEW_DESC*,
                                                    D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++srv_calls;
        seen_srv_dest = dest.ptr;
        seen_srv_resource = resource;
    }
    void STDMETHODCALLTYPE CreateUnorderedAccessView(ID3D12Resource* resource, ID3D12Resource* counter,
                                                     const D3D12_UNORDERED_ACCESS_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++uav_calls;
        seen_uav_resource = resource;
        seen_uav_counter = counter;
        seen_uav_dest = dest.ptr;
        seen_uav_desc_given = desc != nullptr;
        if (desc) {
            seen_uav_format = desc->Format;
            seen_uav_elements = desc->ViewDimension == D3D12_UAV_DIMENSION_BUFFER ? desc->Buffer.NumElements : 0;
        }
    }
    void STDMETHODCALLTYPE CreateRenderTargetView(ID3D12Resource* resource, const D3D12_RENDER_TARGET_VIEW_DESC* desc,
                                                  D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++rtv_calls;
        seen_rtv_resource = resource;
        seen_rtv_dest = dest.ptr;
        seen_rtv_desc_given = desc != nullptr;
        if (desc) {
            seen_rtv_format = desc->Format;
            seen_rtv_mip = desc->ViewDimension == D3D12_RTV_DIMENSION_TEXTURE2D ? desc->Texture2D.MipSlice : ~0u;
        }
    }
    void STDMETHODCALLTYPE CreateDepthStencilView(ID3D12Resource* resource, const D3D12_DEPTH_STENCIL_VIEW_DESC* desc,
                                                  D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++dsv_calls;
        seen_dsv_resource = resource;
        seen_dsv_dest = dest.ptr;
        seen_dsv_desc_given = desc != nullptr;
        if (desc) {
            seen_dsv_format = desc->Format;
            seen_dsv_flags = static_cast<UINT>(desc->Flags);
        }
    }
    void STDMETHODCALLTYPE CreateSampler(const D3D12_SAMPLER_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE dest) override {
        ++sampler_calls;
        seen_sampler_dest = dest.ptr;
        if (desc) seen_sampler = *desc;
    }
    void STDMETHODCALLTYPE CopyDescriptors(UINT dest_ranges, const D3D12_CPU_DESCRIPTOR_HANDLE* dest_starts, const UINT* dest_sizes,
                                           UINT src_ranges, const D3D12_CPU_DESCRIPTOR_HANDLE* src_starts, const UINT* src_sizes,
                                           D3D12_DESCRIPTOR_HEAP_TYPE type) override {
        ++copy_calls;
        seen_copy_dest_ranges = dest_ranges;
        seen_copy_src_ranges = src_ranges;
        seen_copy_dest_sizes_null = dest_sizes == nullptr;
        seen_copy_src_sizes_null = src_sizes == nullptr;
        seen_copy_type = static_cast<int>(type);
        for (UINT i = 0; dest_starts && i < dest_ranges && i < 2; ++i) {
            seen_copy_dest[i] = dest_starts[i].ptr;
            seen_copy_dest_sizes[i] = dest_sizes ? dest_sizes[i] : 0;
        }
        for (UINT i = 0; src_starts && i < src_ranges && i < 2; ++i) {
            seen_copy_src[i] = src_starts[i].ptr;
            seen_copy_src_sizes[i] = src_sizes ? src_sizes[i] : 0;
        }
    }
    void STDMETHODCALLTYPE CopyDescriptorsSimple(UINT count, D3D12_CPU_DESCRIPTOR_HANDLE dest, D3D12_CPU_DESCRIPTOR_HANDLE src,
                                                 D3D12_DESCRIPTOR_HEAP_TYPE type) override {
        ++copy_simple_calls;
        seen_simple_count = count;
        seen_simple_dest = dest.ptr;
        seen_simple_src = src.ptr;
        seen_simple_type = static_cast<int>(type);
    }
    // CreateQueryHeap (slot 39) and GetCopyableFootprints (slot 38, eight arguments: the last four travel on the stack).
    FakeQueryHeap* last_query_heap = nullptr;  // not owned
    unsigned query_heap_calls = 0;
    int seen_query_heap_type = -1;
    UINT seen_query_heap_count = 0;
    HRESULT STDMETHODCALLTYPE CreateQueryHeap(const D3D12_QUERY_HEAP_DESC* desc, REFIID riid, void** out) override {
        ++query_heap_calls;
        if (!desc) return E_INVALIDARG;
        seen_query_heap_type = static_cast<int>(desc->Type);
        seen_query_heap_count = desc->Count;
        if (!out) return S_FALSE;
        auto* heap = new FakeQueryHeap(*desc);
        const HRESULT hr = heap->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_query_heap = heap;
        heap->Release();
        return hr;
    }
    unsigned footprint_calls = 0;
    UINT seen_fp_first = ~0u, seen_fp_count = 0;
    UINT64 seen_fp_base = 0, seen_fp_width = 0;
    UINT seen_fp_mips = 0;
    void STDMETHODCALLTYPE GetCopyableFootprints(const D3D12_RESOURCE_DESC* desc, UINT first, UINT count, UINT64 base,
                                                 D3D12_PLACED_SUBRESOURCE_FOOTPRINT* layouts, UINT* rows, UINT64* row_sizes,
                                                 UINT64* total) override {
        ++footprint_calls;
        seen_fp_first = first;
        seen_fp_count = count;
        seen_fp_base = base;
        seen_fp_width = desc ? desc->Width : 0;
        seen_fp_mips = desc ? desc->MipLevels : 0;
        for (UINT i = 0; desc && i < count && i < 2; ++i) {
            const UINT width = static_cast<UINT>(desc->Width >> (first + i)), height = desc->Height >> (first + i);
            if (layouts) {
                layouts[i].Offset = base + i * 0x1000;
                layouts[i].Footprint.Format = desc->Format;
                layouts[i].Footprint.Width = width;
                layouts[i].Footprint.Height = height;
                layouts[i].Footprint.Depth = 1;
                layouts[i].Footprint.RowPitch = 256;
            }
            if (rows) rows[i] = height;
            if (row_sizes) row_sizes[i] = UINT64{width} * 4;
        }
        if (total) *total = base + 0x3000;
    }
    HRESULT STDMETHODCALLTYPE MakeResident(UINT count, ID3D12Pageable* const* objects) override {
        ++make_resident_calls;
        seen_resident_count = count;
        seen_resident_array = objects;
        for (UINT i = 0; objects && i < count && i < 2; ++i) seen_resident[i] = objects[i];
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Evict(UINT count, ID3D12Pageable* const* objects) override {
        ++evict_calls;
        seen_evict_count = count;
        for (UINT i = 0; objects && i < count && i < 2; ++i) seen_evicted[i] = objects[i];
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateCommandQueue(const D3D12_COMMAND_QUEUE_DESC*, REFIID riid, void** out) override {
        auto* queue = new FakeQueue;
        const HRESULT hr = queue->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_queue = queue;
        queue->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE, REFIID riid, void** out) override {
        auto* allocator = new FakeAllocator;
        const HRESULT hr = allocator->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_allocator = allocator;
        allocator->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateCommandList(UINT, D3D12_COMMAND_LIST_TYPE, ID3D12CommandAllocator* allocator,
                                                ID3D12PipelineState* initial, REFIID riid, void** out) override {
        seen_list_allocator = allocator;
        seen_list_pso = initial;
        auto* list = new FakeList;
        const HRESULT hr = list->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_list = list;
        list->Release();
        return hr;
    }
};

HRESULT STDMETHODCALLTYPE FakeRoot::GetDevice(REFIID riid, void** out) { return device->QueryInterface(riid, out); }
HRESULT STDMETHODCALLTYPE FakePso::GetDevice(REFIID riid, void** out) { return device->QueryInterface(riid, out); }

// ---- calling a table entry the way the title does -----------------------------------------------------------------------

// The device's factory for slot 57: what the description named as its root signature, and a pipeline state of the fake's.
const void* g_native_root = nullptr;
HRESULT native_graphics(ID3D12Device* device, const leonida::native_pso::GraphicsDesc& desc, REFIID riid, void** out) {
    g_native_root = desc.root_signature;
    const D3D12_COMPUTE_PIPELINE_STATE_DESC any{};
    return device->CreateComputePipelineState(&any, riid, out);
}

// Slot `slot` of `object`'s table, entered as guest code: the backend builds the Win64 frame and the thunk runs the host
// function behind it.
template <class R, class... A>
R vcall(void* object, unsigned slot, A... args) {
    void** table = *reinterpret_cast<void***>(object);
    return gta6rt::guest::call<R, void*, A...>(reinterpret_cast<gta6rt_gva>(table[slot]), object, args...);
}

constexpr unsigned kQueryInterface = 0, kAddRef = 1, kRelease = 2;
constexpr unsigned kDeviceGetNodeCount = 7;
constexpr unsigned kDeviceCreateRootSignature = 16;
constexpr unsigned kDeviceCreateFence = 36;
constexpr unsigned kDeviceCreateCommandSignature = 41;
constexpr unsigned kDeviceDeserializeGraphicsPipelineState = 57;  // the Xbox slot: (desc, riid, out)
constexpr unsigned kDeviceCreateComputePipelineState = 62;  // the Xbox slot: (desc, w2, w3, riid, out)
constexpr unsigned kDeviceCreatePipelineState = 86;         // the Xbox slot: (stream, riid, out)
constexpr unsigned kChildGetDevice = 7;                     // ID3D12DeviceChild::GetDevice, after IUnknown (3) and ID3D12Object (4)
constexpr unsigned kFenceGetCompletedValue = 8, kFenceSetEventOnCompletion = 9;  // ID3D12Fence, after IUnknown, ID3D12Object and GetDevice
constexpr unsigned kFenceSignal = 10;
constexpr unsigned kFenceCompletedValueAddress = 12;  // the console's: past ID3D12Fence1, the address of the completed value
constexpr unsigned kDeviceCreateCommittedResource = 27;     // PC order; the console's initial state is mapped on the way
constexpr unsigned kQueuePresentX = 30;                     // the older runtime layout's slot (the default; 32 in the newer one)

// What the COM layer's proxy stands for: the host object behind a pointer the title holds, null for any other pointer.
void* host_behind(void* guest) { return gta6rt::com::host_pointer(reinterpret_cast<std::uint64_t>(guest)); }

// ---- the frame loop ------------------------------------------------------------------------------------------------

constexpr unsigned kDeviceSetFrameIntervalX = 78;
constexpr unsigned kDeviceScheduleFrameEventX = 79;
constexpr unsigned kDeviceWaitFrameEventX = 80;

// What XboxPresentation is on the real path: the device proxy hands the three calls to a presentation handler.
struct FrameLoop {
    leonida::ManualFrameClock clock;
    leonida::FramePacer pacer{clock};
};
HRESULT loop_set_interval(void* ctx, IUnknown*, UINT interval_us, UINT latency, UINT flags) {
    return static_cast<HRESULT>(static_cast<FrameLoop*>(ctx)->pacer.set_frame_interval(interval_us, latency, flags));
}
HRESULT loop_schedule(void* ctx, UINT event, UINT offset_us, UINT flags) {
    return static_cast<HRESULT>(static_cast<FrameLoop*>(ctx)->pacer.schedule_frame_event(event, offset_us, flags));
}
HRESULT loop_wait(void* ctx, UINT event, DWORD timeout_ms, UINT flags, std::uint64_t* token) {
    return static_cast<HRESULT>(static_cast<FrameLoop*>(ctx)->pacer.wait_frame_event(event, timeout_ms, flags, token));
}

// The title's calls, entered as guest code: SetFrameIntervalX(output, interval, latency, flags), ScheduleFrameEventX(event, offset,
// pointer, flags), then WaitFrameEventX(event, timeout, pointer, flags, &token) polled every half millisecond of the loop's clock for
// `window_us`. Returns the frames the title was released for; `first` and `last` are the first and last token it was given.
unsigned frames_released(void* device, FrameLoop& loop, unsigned interval_us, std::uint64_t window_us, std::uint64_t* first,
                         std::uint64_t* last) {
    rt::d3d12_xs::PresentationHandler handler{};
    handler.context = &loop;
    handler.set_frame_interval = loop_set_interval;
    handler.schedule_frame_event = loop_schedule;
    handler.wait_frame_event = loop_wait;
    check(rt::d3d12_xs::set_presentation_handler(device, &handler), "a presentation handler is attached to the device proxy");
    check(vcall<HRESULT>(device, kDeviceSetFrameIntervalX, std::uint64_t(0), std::uint64_t(interval_us), std::uint64_t(1),
                         std::uint64_t(0)) == S_OK,
          "SetFrameIntervalX through slot 78 reached the presentation");
    check(vcall<HRESULT>(device, kDeviceScheduleFrameEventX, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0),
                         std::uint64_t(0)) == S_OK,
          "ScheduleFrameEventX through slot 79 reached the presentation");
    unsigned frames = 0;
    *first = *last = 0;
    for (std::uint64_t t = 0; t < window_us; t += 500) {
        loop.clock.advance_us(500);
        std::uint64_t token = 0;
        const HRESULT hr = vcall<HRESULT>(device, kDeviceWaitFrameEventX, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0),
                                          std::uint64_t(0), &token);
        if (hr != S_OK) continue;
        if (++frames == 1) *first = token;
        *last = token;
    }
    check(rt::d3d12_xs::set_presentation_handler(device, nullptr), "the presentation handler is detached again");
    return frames;
}

// ---- PresentX -------------------------------------------------------------------------------------------------------

// D3D12XBOX_PRESENT_PLANE_PARAMETERS as the title lays it out (the console's x64 layout, 0x48 bytes: xbox_present.h).
struct TitlePlane {
    std::uint64_t Token;
    UINT ResourceCount;
    ID3D12Resource* const* ppResources;
    const void* pSrcViewRects;
    const void* pDestPlacementBase;
    int ColorSpace;
    int ScaleFilter;
    UINT ExtendedDescCount;
    const void* pExtendedDescs;
    UINT Flags;
};
static_assert(sizeof(TitlePlane) == 0x48 && offsetof(TitlePlane, ResourceCount) == 0x08 && offsetof(TitlePlane, ppResources) == 0x10,
              "the console's plane layout");

// What the presentation sees: the host code the proxy hands PresentX to, here a recorder that reads the first plane the way
// XboxPresentation does (Token, ResourceCount, ppResources[0], the rest).
struct PresentSpy {
    unsigned calls = 0;
    UINT plane_count = ~0u;
    const void* planes = nullptr;
    const void* params = nullptr;
    std::uint64_t token = 0;
    UINT resource_count = 0;
    ID3D12Resource* const* resources = nullptr;
    void* first_resource = nullptr;
    const void* src_rects = nullptr;
    int color_space = -1;
    int scale_filter = -1;
    UINT flags = ~0u;
};
HRESULT spy_present_x(void* ctx, UINT plane_count, const void* planes, const void* params) {
    auto* spy = static_cast<PresentSpy*>(ctx);
    ++spy->calls;
    spy->plane_count = plane_count;
    spy->planes = planes;
    spy->params = params;
    if (planes && plane_count) {
        const auto* plane = static_cast<const TitlePlane*>(planes);
        spy->token = plane->Token;
        spy->resource_count = plane->ResourceCount;
        spy->resources = plane->ppResources;
        spy->first_resource = plane->ppResources ? static_cast<void*>(plane->ppResources[0]) : nullptr;
        spy->src_rects = plane->pSrcViewRects;
        spy->color_space = plane->ColorSpace;
        spy->scale_filter = plane->ScaleFilter;
        spy->flags = plane->Flags;
    }
    return S_OK;
}

// The command objects a frame uses, left alive for the PresentX phase and released by the caller.
struct CommandObjects {
    void* allocator = nullptr;
    void* list = nullptr;
    void* queue = nullptr;
};
CommandObjects run_command_objects(void* device, FakeDevice* fake, void* root, void* pso, void* fence);
void run_present(void* device, FakeDevice* fake, void* queue, void* root, unsigned present_slot = kQueuePresentX);
void run_descriptors(void* device, FakeDevice* fake, void* list);
void run_list_copies(void* device, FakeDevice* fake, void* list, void* signature);
void run_list_state(void* device, FakeDevice* fake, void* list);
void run_device_views(void* device, FakeDevice* fake);
void run_list_queries(void* device, FakeDevice* fake, void* list, void* allocator);
void run_list_compute(void* device, FakeDevice* fake, void* list, void* root, void* pso);
void run_names(void* device, FakeDevice* fake, void* queue, void* fence, void* allocator, void* list, void* root);
void run_device_info(void* device, FakeDevice* fake, void* queue, void* fence, void* allocator, void* list);
void run_newer_queue_layout();
void run_title_resources(void* device, FakeDevice* fake);

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    gta6rt_isa_config cfg{};
    check(gta6rt_isa_init(&cfg) == GTA6RT_OK, "isa_init");
    check(gta6rt_shims_init() == GTA6RT_OK, "shims_init");
    // The registration also registers the COM layer's tables, the resolver of the hand-built proxies and the GetDevice mapper.
    check(gta6rt_d3d12_vulkan_register() == GTA6RT_OK, "d3d12_vulkan_register");

    auto* fake = new FakeDevice;  // one reference: the proxy takes it over when it is made
    void* device = nullptr;
    HRESULT hr = rt::d3d12_xs::create_device_proxy(fake, __uuidof(ID3D12Device), &device, /*console_lists=*/true);
    check(SUCCEEDED(hr) && device != nullptr, "create_device_proxy over the fake device");
    if (!device) {
        delete fake;
        std::printf("xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
        return 1;
    }
    check(rt::d3d12_xs::is_device_proxy(device), "the pointer the title gets is a device proxy");
    void** table = *reinterpret_cast<void***>(device);
    check(table[kQueryInterface] && table[kAddRef] && table[kRelease] && table[kDeviceCreateRootSignature] &&
              table[kDeviceCreatePipelineState],
          "the table entries are there");

    // ---- the first entry into a thunk from the host: does the ISA run a thunk address as the target of a guest call? ----
    {
        gta6rt_guest_args args{};
        args.args[0] = reinterpret_cast<std::uintptr_t>(device);
        args.count = 1;
        gta6rt_guest_ret ret{};
        const gta6rt_status st = gta6rt_isa_call_guest(reinterpret_cast<gta6rt_gva>(table[kAddRef]), &args, &ret);
        std::printf("     AddRef through the thunk: status %s, rax=%llu\n", gta6rt_status_name(st),
                    static_cast<unsigned long long>(ret.rax));
        check(st == GTA6RT_OK && ret.rax == 2, "a thunk address is entered through the ISA, and AddRef answers 2");
        if (st != GTA6RT_OK || ret.rax != 2) {
            std::printf("xs_wall_test: the ISA did not run the thunk; nothing below can be tested\n");
            std::printf("xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
            return 1;
        }
        gta6rt_isa_call_guest(reinterpret_cast<gta6rt_gva>(table[kRelease]), &args, &ret);
        check(ret.rax == 1, "Release answers 1 again");
    }

    // ---- IUnknown through the thunks (hand-built word handlers) ----
    {
        void* same = nullptr;
        const HRESULT qhr = vcall<HRESULT>(device, kQueryInterface, &__uuidof(IUnknown), &same);
        check(SUCCEEDED(qhr) && same == device, "QueryInterface(IUnknown) answers the proxy itself");
        if (same) vcall<ULONG>(device, kRelease);
    }

    // ---- a PC method that no Xbox code changes: the typed handler of the COM layer, the fake behind it ----
    check(vcall<UINT>(device, kDeviceGetNodeCount) == 1, "GetNodeCount through the thunk answers the fake's 1");

    // ---- GetAdapterLuid (slot 43): eight bytes, so the title expects the value in RAX and has no result buffer in RDX; a host caller ----
    // ---- (the runtime's own tests) gets the PC form with the buffer. The classifier of the guest's images is a stand-in for this call.
    {
        constexpr unsigned kDeviceGetAdapterLuid = 43;
        LUID pc_form{};
        vcall<void>(device, kDeviceGetAdapterLuid, &pc_form);
        check(pc_form.LowPart == kFakeLuidLow && pc_form.HighPart == kFakeLuidHigh,
              "GetAdapterLuid (slot 43) from a host caller: the PC form writes the buffer");
        rt::d3d12_xs::set_console_caller([](std::uint64_t) { return true; });
        const std::uint64_t in_rax = vcall<std::uint64_t>(device, kDeviceGetAdapterLuid);
        rt::d3d12_xs::set_console_caller(nullptr);
        check(in_rax == ((std::uint64_t{static_cast<std::uint32_t>(kFakeLuidHigh)} << 32) | kFakeLuidLow),
              "GetAdapterLuid (slot 43) from the title: the eight bytes come back in RAX, nothing is written through RDX");
    }

    // ---- an object the host makes comes back as a proxy the title can call ----
    void* root = nullptr;
    const unsigned char blob[8] = {'D', 'X', 'B', 'C', 0, 0, 0, 0};
    hr = vcall<HRESULT>(device, kDeviceCreateRootSignature, UINT(7), static_cast<const void*>(blob), SIZE_T(sizeof blob),
                        &__uuidof(ID3D12RootSignature), &root);
    check(SUCCEEDED(hr) && root != nullptr, "CreateRootSignature returns an object (five arguments, one on the stack)");
    check(fake->seen_node_mask == 7 && fake->seen_blob_size == sizeof blob,
          "its arguments reached the fake (node mask 7, blob size 8)");
    void* const host_root = static_cast<void*>(static_cast<ID3D12RootSignature*>(fake->last_root));
    check(root != nullptr && root != host_root, "the title does not get the host pointer");
    check(root != nullptr && host_behind(root) == host_root, "it is the COM layer's proxy of the fake root signature");
    if (!root) {
        std::printf("xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
        return 1;
    }
    {
        const ULONG up = vcall<ULONG>(root, kAddRef);
        const ULONG down = vcall<ULONG>(root, kRelease);
        check(up == 2 && down == 1, "the proxy counts for the title (the host object keeps its own count)");
    }

    // ---- GetDevice on that object gives the proxy the title holds ----
    {
        void* got = nullptr;
        const HRESULT ghr = vcall<HRESULT>(root, kChildGetDevice, &__uuidof(ID3D12Device), &got);
        check(SUCCEEDED(ghr) && got == device, "GetDevice on a COM-layer object answers the title's device proxy");
        if (got) vcall<ULONG>(got, kRelease);  // the reference GetDevice gave
    }

    // ---- a root signature inside a description is taken back to the host object (slot 62) ----
    void* compute = nullptr;
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
        desc.pRootSignature = reinterpret_cast<ID3D12RootSignature*>(root);  // the title's pointer: the proxy
        hr = vcall<HRESULT>(device, kDeviceCreateComputePipelineState, &desc, std::uint64_t(0), std::uint64_t(0),
                            &__uuidof(ID3D12PipelineState), &compute);
        check(SUCCEEDED(hr) && compute != nullptr, "slot 62 (compute pipeline state) returns an object");
        check(fake->seen_compute_root == static_cast<ID3D12RootSignature*>(fake->last_root),
              "the fake saw the host root signature in the description, not the proxy");
        check(desc.pRootSignature == reinterpret_cast<ID3D12RootSignature*>(root), "the title's own description was not written");
        check(compute != nullptr && host_behind(compute) != nullptr && host_behind(compute) != compute,
              "the pipeline state comes back as a COM-layer proxy");
    }

    // ---- a root signature inside a pipeline state stream is replaced in a copy (slot 86) ----
    void* streamed = nullptr;
    {
        struct alignas(8) Stream {
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE root_type;
            ID3D12RootSignature* root;
            D3D12_PIPELINE_STATE_SUBOBJECT_TYPE mask_type;
            UINT mask;
        } stream{D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE, reinterpret_cast<ID3D12RootSignature*>(root),
                 D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK, 0xffffffffu};
        static_assert(sizeof(Stream) == 24, "type, pointer, type, value, padded");
        D3D12_PIPELINE_STATE_STREAM_DESC desc{sizeof stream, &stream};
        hr = vcall<HRESULT>(device, kDeviceCreatePipelineState, &desc, &__uuidof(ID3D12PipelineState), &streamed);
        check(SUCCEEDED(hr) && streamed != nullptr, "slot 86 (pipeline state stream) returns an object");
        check(fake->seen_stream_size == sizeof stream, "the whole stream reached the fake");
        check(fake->seen_stream_root == static_cast<ID3D12RootSignature*>(fake->last_root),
              "the fake saw the host root signature in the stream, not the proxy");
        check(stream.root == reinterpret_cast<ID3D12RootSignature*>(root), "the title's own stream was not written");
    }

    // ---- a root signature inside the console's own graphics description, which goes to the device's factory (slot 57) ----
    {
        leonida::native_pso::GraphicsDesc desc{};
        desc.root_signature = root;
        rt::d3d12_xs::set_device_native_graphics_factory(device, &native_graphics);
        void* native = nullptr;
        hr = vcall<HRESULT>(device, kDeviceDeserializeGraphicsPipelineState, &desc, &__uuidof(ID3D12PipelineState), &native);
        check(SUCCEEDED(hr) && native != nullptr, "slot 57 (graphics pipeline from the console's description) returns an object");
        check(g_native_root == static_cast<ID3D12RootSignature*>(fake->last_root),
              "the factory saw the host root signature in the description, not the proxy");
        check(desc.root_signature == root, "the title's own description was not written");
        rt::d3d12_xs::set_device_native_graphics_factory(device, nullptr);
        if (native) vcall<ULONG>(native, kRelease);
    }

    // ---- an object among the arguments of a slot this file handles (slot 41) ----
    void* signature = nullptr;
    {
        D3D12_COMMAND_SIGNATURE_DESC desc{};
        D3D12_INDIRECT_ARGUMENT_DESC arg{};
        arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
        desc.ByteStride = 16;
        desc.NumArgumentDescs = 1;
        desc.pArgumentDescs = &arg;
        hr = vcall<HRESULT>(device, kDeviceCreateCommandSignature, &desc, reinterpret_cast<std::uint64_t>(root),
                            &__uuidof(ID3D12CommandSignature), &signature);
        check(SUCCEEDED(hr) && signature != nullptr, "slot 41 (command signature) returns an object");
        check(fake->seen_signature_root == static_cast<ID3D12RootSignature*>(fake->last_root),
              "the fake saw the host root signature among the arguments");
    }

    // ---- a hand-built child proxy (slot 36, a fence), and a call forwarded through the typed tables ----
    void* fence = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreateFence, std::uint64_t(5), std::uint32_t(0), &__uuidof(ID3D12Fence), &fence);
    check(SUCCEEDED(hr) && fence != nullptr, "slot 36 (fence) returns an object");
    if (fence) {
        check(rt::d3d12_xs::real_object_behind_proxy(fence) == static_cast<IUnknown*>(static_cast<ID3D12Fence1*>(fake->last_fence)),
              "it is the hand-built fence proxy of the fake fence");
        const HRESULT shr = vcall<HRESULT>(fence, kFenceSignal, std::uint64_t(77));
        check(SUCCEEDED(shr) && fake->last_fence->signaled == 77, "Signal(77) through the fence proxy reached the fake fence");
        void* got = nullptr;
        const HRESULT ghr = vcall<HRESULT>(fence, kChildGetDevice, &__uuidof(ID3D12Device), &got);
        check(SUCCEEDED(ghr) && got == device, "the fence proxy's GetDevice answers the title's device proxy");
        if (got) vcall<ULONG>(got, kRelease);

        // The fence as the title waits on it: GetCompletedValue answers in RAX, SetEventOnCompletion reaches the host fence with the title's
        // value and event, and the console's slot 12 answers the address of a word the title polls (it never calls the proxy again to see
        // the GPU finish: the proxy keeps the word current by waiting on the host fence).
        const std::uint64_t completed_now = vcall<std::uint64_t>(fence, kFenceGetCompletedValue);
        check(completed_now == 77, "GetCompletedValue (slot 8) answers the host fence's value in RAX (77 after the Signal)");
        void* const title_event = reinterpret_cast<void*>(0xE11E);
        const HRESULT ehr = vcall<HRESULT>(fence, kFenceSetEventOnCompletion, std::uint64_t(123), title_event);
        check(SUCCEEDED(ehr) && fake->last_fence->event_calls == 1 && fake->last_fence->seen_event_value == 123 &&
                  fake->last_fence->seen_event == title_event,
              "SetEventOnCompletion (slot 9) reached the host fence with the title's value and event");
        std::printf("     entering fence slot 12 (the address of the completed value)\n");
        std::fflush(stdout);
        const std::uint64_t address = vcall<std::uint64_t>(fence, kFenceCompletedValueAddress, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0));
        check(address != 0 && (address & 7) == 0, "slot 12 answers an aligned address");
        if (address != 0 && (address & 7) == 0) {
            const volatile std::uint64_t* const word = reinterpret_cast<const volatile std::uint64_t*>(address);
            check(*word == 77, "the word at that address holds the host fence's value");
            fake->last_fence->value = 91;  // the GPU finishes more work: nobody calls the proxy
            bool moved = false;
            for (int i = 0; i < 400 && !moved; ++i) {
                moved = *word == 91;
                if (!moved) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            check(moved, "the word moves to the fence's new value (91) on its own, with no call into the proxy (waited up to 4 s)");
            check(vcall<std::uint64_t>(fence, kFenceCompletedValueAddress, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0)) == address,
                  "a second call answers the same address");
            const std::uint64_t armed = fake->last_fence->event_calls;
            std::printf("     the proxy armed the host fence %u time(s) besides the title's call\n", unsigned(armed) > 0 ? unsigned(armed) - 1 : 0u);
        }
    }

    // ---- the frame loop of a title, through the device proxy's slots 78 to 80 (the pacer is on a manual clock) ----
    {
        std::uint64_t first = 0, last = 0;
        {
            FrameLoop loop;  // as the title asks: 60 frames a second, no floor
            const unsigned frames = frames_released(device, loop, 16666, 1000000, &first, &last);
            std::printf("     no floor: %u frames released in one second of the loop's clock\n", frames);
            check(frames == 60, "the title that asks for 16666 us is released for 60 frames in a second");
            check(first == 1 && last == frames, "the tokens it was given are 1, 2, 3 ... one per frame");
        }
        {
            FrameLoop loop;  // the app's default: PORTBETA_TARGET_FPS=30
            check(leonida::apply_target_fps(loop.pacer, "30") == 33333, "PORTBETA_TARGET_FPS=30 sets the floor of 33333 us");
            const unsigned frames = frames_released(device, loop, 16666, 1000000, &first, &last);
            std::printf("     floor 30: %u frames released in one second of the loop's clock\n", frames);
            check(frames == 30, "with the 30 fps floor the same title is released for 30 frames in a second");
            check(first == 1 && last == frames, "and its tokens are still 1, 2, 3 ... one per frame");
        }
    }

    // ---- the command objects of a frame, then PresentX on the queue ----
    CommandObjects frame = run_command_objects(device, fake, root, compute, fence);
    if (frame.list) run_descriptors(device, fake, frame.list);
    if (frame.list) run_list_copies(device, fake, frame.list, signature);
    if (frame.list) run_list_state(device, fake, frame.list);
    run_device_views(device, fake);
    if (frame.list) run_list_queries(device, fake, frame.list, frame.allocator);
    if (frame.list) run_list_compute(device, fake, frame.list, root, compute);
    run_title_resources(device, fake);
    run_device_info(device, fake, frame.queue, fence, frame.allocator, frame.list);
    run_names(device, fake, frame.queue, fence, frame.allocator, frame.list, root);
    if (frame.queue) run_present(device, fake, frame.queue, root);
    run_newer_queue_layout();

    // ---- let go of everything; nothing may stay alive ----
    if (frame.queue) vcall<ULONG>(frame.queue, kRelease);
    if (frame.list) vcall<ULONG>(frame.list, kRelease);
    if (frame.allocator) vcall<ULONG>(frame.allocator, kRelease);
    if (fence) vcall<ULONG>(fence, kRelease);
    if (signature) vcall<ULONG>(signature, kRelease);
    if (streamed) vcall<ULONG>(streamed, kRelease);
    if (compute) vcall<ULONG>(compute, kRelease);
    vcall<ULONG>(root, kRelease);
    // The device proxy owns the reference of this test's fake: its last Release is the fake's.
    const ULONG last = vcall<ULONG>(device, kRelease);
    check(last == 0, "the last Release of the device proxy reaches zero");
    check(g_alive.load() == 0, "no fake object is left alive");

    std::printf("xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

namespace {

// The console slot of a PC list slot, found through the same table the proxy uses (first match).
unsigned console_slot_of(unsigned pc_slot) {
    for (unsigned c = 0; c < 160; ++c)
        if (rt::d3d12_xs::console_to_pc_list_slot(c) == pc_slot) return c;
    return 0;
}

// A resource the way a title makes one: device slot 27 (CreateCommittedResource; the title's call has seven arguments after the device
// and the console's initial state is mapped on the way). The answer is a COM-layer proxy like any other object, whose host object is the
// fake's `last_resource`. The caller releases it. Null when the call failed.
void* make_resource(void* device) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 1920;
    desc.Height = 1080;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    std::printf("     entering slot 27 (CreateCommittedResource)\n");
    std::fflush(stdout);
    void* resource = nullptr;
    const HRESULT hr = vcall<HRESULT>(device, kDeviceCreateCommittedResource, &heap, std::uint64_t(0), &desc,
                                      std::uint64_t(D3D12_RESOURCE_STATE_COMMON), std::uint64_t(0), &__uuidof(ID3D12Resource), &resource);
    return SUCCEEDED(hr) ? resource : nullptr;
}

// What a title does right after it has a device: an allocator, a list made over it, commands recorded and the list submitted to a
// queue. Each step prints before it runs, so that a crash shows which slot was entered last (in the CI log of this program).
CommandObjects run_command_objects(void* device, FakeDevice* fake, void* root, void* pso, void* fence) {
    CommandObjects made;
    constexpr unsigned kDeviceCreateCommandQueue = 8, kDeviceCreateCommandAllocator = 9, kDeviceCreateCommandList = 12;
    constexpr unsigned kAllocatorReset = 8;
    constexpr unsigned kListClose = 9, kListDrawInstanced = 12, kListSetPipelineState = 25, kConsoleReset = 139, kConsoleBarrier = 146;
    constexpr unsigned kQueueExecuteCommandLists = 10, kQueueSignal = 14;
    const unsigned set_graphics_root = console_slot_of(30);
    std::printf("---- the command objects of a frame: allocator, command list and queue behind the proxies ----\n");
    std::printf("     console slot of SetGraphicsRootSignature: %u\n", set_graphics_root);
    std::fflush(stdout);

    // ---- an allocator (slot 9): wrapped because it answers the Vulkan layer's tag ----
    void*& allocator = made.allocator;
    std::printf("     entering slot 9 (CreateCommandAllocator)\n");
    std::fflush(stdout);
    HRESULT hr = vcall<HRESULT>(device, kDeviceCreateCommandAllocator, std::uint64_t(D3D12_COMMAND_LIST_TYPE_DIRECT),
                                &__uuidof(ID3D12CommandAllocator), &allocator);
    check(SUCCEEDED(hr) && allocator != nullptr, "CreateCommandAllocator returns an object");
    check(allocator && rt::d3d12_xs::is_allocator_proxy(allocator), "it is the hand-built allocator proxy (the fake answered the tag)");
    if (allocator) {
        std::printf("     entering allocator slot 8 (Reset)\n");
        std::fflush(stdout);
        const HRESULT reset = vcall<HRESULT>(allocator, kAllocatorReset);
        check(SUCCEEDED(reset) && fake->last_allocator && fake->last_allocator->resets == 1, "Reset through the proxy reached the fake allocator");
    }

    // ---- a command list over it (slot 12): the title's allocator proxy has to reach the host as the host allocator ----
    void*& list = made.list;
    if (allocator) {
        std::printf("     entering slot 12 (CreateCommandList)\n");
        std::fflush(stdout);
        hr = vcall<HRESULT>(device, kDeviceCreateCommandList, std::uint64_t(0), std::uint64_t(D3D12_COMMAND_LIST_TYPE_DIRECT),
                            reinterpret_cast<std::uint64_t>(allocator), std::uint64_t(0), &__uuidof(ID3D12GraphicsCommandList), &list);
        check(SUCCEEDED(hr) && list != nullptr, "CreateCommandList returns an object");
        check(fake->seen_list_allocator == static_cast<ID3D12CommandAllocator*>(fake->last_allocator),
              "the fake saw the host allocator, not the proxy");
        check(list && rt::d3d12_xs::is_list_proxy(list), "it is the console-shaped list proxy");
        check(list && rt::d3d12_xs::list_proxy_real_list(list) ==
                          static_cast<ID3D12CommandList*>(static_cast<ID3D12GraphicsCommandList8*>(fake->last_list)),
              "the list proxy wraps the fake list");
    }

    // ---- commands through the console slots ----
    if (list) {
        std::printf("     entering the list's console slots: Close, Reset, SetPipelineState, SetGraphicsRootSignature, DrawInstanced\n");
        std::fflush(stdout);
        FakeList* const real = fake->last_list;
        check(SUCCEEDED(vcall<HRESULT>(list, kListClose)) && real && real->closes == 1, "Close (slot 9) reached the fake list");
        check(SUCCEEDED(vcall<HRESULT>(list, kConsoleReset, reinterpret_cast<std::uint64_t>(allocator), reinterpret_cast<std::uint64_t>(pso))) &&
                  real && real->resets == 1,
              "Reset (slot 139) reached the fake list");
        check(real && real->reset_allocator == static_cast<ID3D12CommandAllocator*>(fake->last_allocator), "Reset got the host allocator");
        check(real && pso && real->reset_pso != nullptr && real->reset_pso != reinterpret_cast<ID3D12PipelineState*>(pso),
              "Reset got a pipeline state that is not the title's proxy");
        vcall<void>(list, kListSetPipelineState, reinterpret_cast<std::uint64_t>(pso));
        check(real && real->pso != nullptr && real->pso != reinterpret_cast<ID3D12PipelineState*>(pso),
              "SetPipelineState (slot 25) got the host pipeline state");
        if (set_graphics_root) vcall<void>(list, set_graphics_root, reinterpret_cast<std::uint64_t>(root));
        check(set_graphics_root && real && real->graphics_root == static_cast<ID3D12RootSignature*>(fake->last_root),
              "SetGraphicsRootSignature got the host root signature");
        vcall<void>(list, kListDrawInstanced, std::uint64_t(3), std::uint64_t(1), std::uint64_t(0), std::uint64_t(0));
        check(real && real->draw_vertices == 3 && real->draw_instances == 1, "DrawInstanced(3, 1, 0, 0) reached the fake list");

        // The enhanced barrier (console slot 146, PC slot 80): groups whose arrays name a resource the title holds, which on arm64 is the COM
        // layer's proxy (made here through slot 27, as a title makes one). The host list must be given the host object behind it and copies
        // of the arrays; the title's own arrays are left alone.
        void* resource = make_resource(device);
        check(resource != nullptr && fake->last_resource != nullptr, "a resource for the barriers is made through slot 27");
        if (resource && fake->last_resource) {
            ID3D12Resource* const host_resource = static_cast<ID3D12Resource*>(fake->last_resource);
            ID3D12Resource* const held = reinterpret_cast<ID3D12Resource*>(resource);
            std::printf("     entering the list's slot 146 (Barrier): a texture, a buffer and a global group\n");
            std::fflush(stdout);
            D3D12_TEXTURE_BARRIER texture{};
            texture.pResource = held;
            texture.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST;
            texture.LayoutAfter = D3D12_BARRIER_LAYOUT_SHADER_RESOURCE;
            D3D12_BUFFER_BARRIER buffer{};
            buffer.pResource = held;
            buffer.Size = 256;
            D3D12_GLOBAL_BARRIER global{};
            D3D12_BARRIER_GROUP groups[3] = {};
            groups[0].Type = D3D12_BARRIER_TYPE_TEXTURE;
            groups[0].NumBarriers = 1;
            groups[0].pTextureBarriers = &texture;
            groups[1].Type = D3D12_BARRIER_TYPE_BUFFER;
            groups[1].NumBarriers = 1;
            groups[1].pBufferBarriers = &buffer;
            groups[2].Type = D3D12_BARRIER_TYPE_GLOBAL;
            groups[2].NumBarriers = 1;
            groups[2].pGlobalBarriers = &global;
            vcall<void>(list, kConsoleBarrier, UINT(3), static_cast<const D3D12_BARRIER_GROUP*>(groups));
            check(real && real->barrier_calls == 1 && real->barrier_group_count == 3, "Barrier (slot 146) reached the fake list with three groups");
            check(real && real->barrier_groups != nullptr && real->barrier_groups != groups, "the host list got a copy of the groups, not the title's array");
            check(real && real->barrier_types[0] == D3D12_BARRIER_TYPE_TEXTURE && real->barrier_types[1] == D3D12_BARRIER_TYPE_BUFFER &&
                      real->barrier_types[2] == D3D12_BARRIER_TYPE_GLOBAL,
                  "the three groups arrived in order, with their types");
            check(real && real->barrier_texture_resource == host_resource, "the texture barrier's resource is the host object, not the title's proxy");
            check(real && real->barrier_buffer_resource == host_resource, "the buffer barrier's resource is the host object, not the title's proxy");
            check(real && real->barrier_layout_after == D3D12_BARRIER_LAYOUT_SHADER_RESOURCE && real->barrier_buffer_size == 256,
                  "the other fields of the barriers came through");
            check(texture.pResource == held && buffer.pResource == held && groups[0].pTextureBarriers == &texture &&
                      groups[1].pBufferBarriers == &buffer,
                  "the title's own arrays still name its proxy");
            vcall<ULONG>(resource, kRelease);
        }
    }

    // ---- a queue (slot 8) and the list submitted to it ----
    void*& queue = made.queue;
    {
        D3D12_COMMAND_QUEUE_DESC desc{};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        std::printf("     entering slot 8 (CreateCommandQueue)\n");
        std::fflush(stdout);
        hr = vcall<HRESULT>(device, kDeviceCreateCommandQueue, &desc, &__uuidof(ID3D12CommandQueue), &queue);
        check(SUCCEEDED(hr) && queue != nullptr, "CreateCommandQueue returns an object");
        check(queue && rt::d3d12_xs::is_queue_proxy(queue), "it is the hand-built queue proxy");
    }
    if (queue && list) {
        std::printf("     entering queue slots 10 (ExecuteCommandLists) and 14 (Signal)\n");
        std::fflush(stdout);
        void* lists[1] = {list};
        vcall<void>(queue, kQueueExecuteCommandLists, UINT(1), static_cast<void* const*>(lists));
        FakeQueue* const q = fake->last_queue;
        check(q && q->executes == 1 && q->executed_count == 1, "ExecuteCommandLists reached the fake queue");
        check(q && q->executed_first == static_cast<ID3D12CommandList*>(static_cast<ID3D12GraphicsCommandList8*>(fake->last_list)),
              "it saw the host list, not the proxy");
    }
    if (queue && fence) {
        const HRESULT sig = vcall<HRESULT>(queue, kQueueSignal, reinterpret_cast<std::uint64_t>(fence), std::uint64_t(9));
        FakeQueue* const q = fake->last_queue;
        check(SUCCEEDED(sig) && q && q->signaled_value == 9, "Signal(fence, 9) reached the fake queue");
        check(q && q->signaled_fence == static_cast<ID3D12Fence*>(static_cast<ID3D12Fence1*>(fake->last_fence)),
              "it saw the host fence, not the proxy");
    }
    std::printf("---- the command objects done ----\n");
    std::fflush(stdout);
    return made;
}

// The descriptor heaps a title makes first: a heap (device slot 14), the heap's start handles (slots 9 and 10, which answer in RAX, as the
// console's do), views written through those handles (device slots 17 and 18) and the heap table of a command list (console slots 32 and
// 36). What the title is told for a CPU start is either the fake's own value or, when the title's XMem hook backs the heap with memory
// of its own, that address; either way a view written at a handle the title computed must reach the host at the same offset into the
// host heap, and that is what is checked.
void run_descriptors(void* device, FakeDevice* fake, void* list) {
    constexpr unsigned kDeviceCreateDescriptorHeap = 14, kDeviceGetDescriptorHandleIncrementSize = 15;
    constexpr unsigned kDeviceCreateConstantBufferView = 17, kDeviceCreateShaderResourceView = 18;
    constexpr unsigned kHeapGetDesc = 8, kHeapGetCpuStart = 9, kHeapGetGpuStart = 10;
    const unsigned set_heaps = console_slot_of(28), set_table = console_slot_of(32);
    std::printf("---- descriptor heaps: a heap, its start handles, views written through them, the list's heap table ----\n");
    std::printf("     console slots of SetDescriptorHeaps and SetGraphicsRootDescriptorTable: %u and %u\n", set_heaps, set_table);
    std::fflush(stdout);

    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = 4;
    desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    void* heap = nullptr;
    std::printf("     entering slot 14 (CreateDescriptorHeap)\n");
    std::fflush(stdout);
    HRESULT hr = vcall<HRESULT>(device, kDeviceCreateDescriptorHeap, &desc, &__uuidof(ID3D12DescriptorHeap), &heap);
    check(SUCCEEDED(hr) && heap != nullptr, "CreateDescriptorHeap (slot 14) returns an object");
    FakeHeap* const host = fake->last_heap;
    check(host != nullptr && host->desc.Type == desc.Type && host->desc.NumDescriptors == 4 && host->desc.Flags == desc.Flags,
          "the fake saw the title's description");
    if (!heap || !host) return;
    check(rt::d3d12_xs::is_heap_proxy(heap), "it is the hand-built descriptor heap proxy");
    check(rt::d3d12_xs::heap_proxy_real_heap(heap) == static_cast<ID3D12DescriptorHeap*>(host), "the heap proxy wraps the fake heap");

    // GetDesc (slot 8): sixteen bytes, so the result comes back through the hidden pointer in RDX.
    D3D12_DESCRIPTOR_HEAP_DESC got{};
    got.NumDescriptors = 999;
    std::printf("     entering heap slots 8, 9 and 10 (GetDesc and the start handles)\n");
    std::fflush(stdout);
    vcall<void>(heap, kHeapGetDesc, &got);
    check(got.Type == desc.Type && got.NumDescriptors == 4 && got.Flags == desc.Flags, "GetDesc (slot 8) wrote the description through the hidden pointer");
    // The same call in the order the retail title makes such a call (measured for the device's GetCustomHeapProperties): the result buffer
    // in RCX and the heap in RDX, where the order above has the heap first.
    D3D12_DESCRIPTOR_HEAP_DESC got_c{};
    got_c.NumDescriptors = 999;
    void* const answered_c = gta6rt::guest::call<void*, void*, void*>(
        reinterpret_cast<gta6rt_gva>((*reinterpret_cast<void***>(heap))[kHeapGetDesc]), &got_c, heap);
    check(got_c.Type == desc.Type && got_c.NumDescriptors == 4 && got_c.Flags == desc.Flags,
          "GetDesc (slot 8) called with the result buffer first (the console's order) wrote the description too");
    check(answered_c == &got_c, "and answered the buffer");

    // The start handles come back in RAX.
    const std::uint64_t cpu = vcall<std::uint64_t>(heap, kHeapGetCpuStart);
    const std::uint64_t gpu = vcall<std::uint64_t>(heap, kHeapGetGpuStart);
    const bool own_memory = cpu != kFakeCpuStart;
    std::printf("     CPU start the title is told: %#llx (the fake heap's %#llx)%s; GPU start %#llx (the fake heap's %#llx)\n",
                static_cast<unsigned long long>(cpu), static_cast<unsigned long long>(kFakeCpuStart),
                own_memory ? ", memory of the title's own" : "", static_cast<unsigned long long>(gpu),
                static_cast<unsigned long long>(kFakeGpuStart));
    check(cpu != 0, "GetCPUDescriptorHandleForHeapStart (slot 9) answers a handle in RAX");
    check(gpu == kFakeGpuStart, "GetGPUDescriptorHandleForHeapStart (slot 10) answers the fake heap's GPU start in RAX");

    const UINT stride = vcall<UINT>(device, kDeviceGetDescriptorHandleIncrementSize, std::uint64_t(desc.Type));
    check(stride == kFakeDescriptorSize, "GetDescriptorHandleIncrementSize (slot 15) answers the fake's");

    // A constant buffer view at descriptor 1.
    D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
    cbv.BufferLocation = 0x40000;
    cbv.SizeInBytes = 256;
    std::printf("     entering slots 17 (CreateConstantBufferView) and 18 (CreateShaderResourceView)\n");
    std::fflush(stdout);
    vcall<void>(device, kDeviceCreateConstantBufferView, &cbv, std::uint64_t(cpu + std::uint64_t{stride}));
    check(fake->cbv_calls == 1 && fake->seen_cbv_size == 256, "CreateConstantBufferView (slot 17) reached the fake with the title's description");
    check(fake->seen_cbv_dest == kFakeCpuStart + stride, "its destination is descriptor 1 of the fake heap, whatever handle the title was told");

    // A shader resource view at descriptor 2, over a resource the title holds (the COM layer's proxy).
    void* resource = make_resource(device);
    check(resource != nullptr && fake->last_resource != nullptr, "a resource for the view is made through slot 27");
    if (resource && fake->last_resource) {
        vcall<void>(device, kDeviceCreateShaderResourceView, resource, static_cast<const D3D12_SHADER_RESOURCE_VIEW_DESC*>(nullptr),
                    std::uint64_t(cpu + 2 * std::uint64_t{stride}));
        check(fake->srv_calls == 1 && fake->seen_srv_resource == static_cast<ID3D12Resource*>(fake->last_resource),
              "CreateShaderResourceView (slot 18) got the host resource, not the title's proxy");
        check(fake->seen_srv_dest == kFakeCpuStart + 2 * stride, "its destination is descriptor 2 of the fake heap");

        // Methods of the resource the title calls itself. GetDesc returns 56 bytes through a hidden pointer; the title makes such a call
        // with the result buffer first and the resource second (see the heap above), a caller of the PC form the other way round.
        constexpr unsigned kResourceGetDesc = 10, kResourceGetGpuVirtualAddress = 11;
        D3D12_RESOURCE_DESC pc_order{};
        pc_order.Width = 1;
        vcall<void>(resource, kResourceGetDesc, &pc_order);
        check(pc_order.Width == 1920 && pc_order.Height == 1080 && pc_order.Format == DXGI_FORMAT_R8G8B8A8_UNORM,
              "ID3D12Resource::GetDesc (slot 10), object first, returns the description the host resource was made with");
        D3D12_RESOURCE_DESC console_order{};
        console_order.Width = 1;
        void* const answered = gta6rt::guest::call<void*, void*, void*>(
            reinterpret_cast<gta6rt_gva>((*reinterpret_cast<void***>(resource))[kResourceGetDesc]), &console_order, resource);
        check(console_order.Width == 1920 && console_order.Height == 1080 && console_order.Format == DXGI_FORMAT_R8G8B8A8_UNORM,
              "GetDesc called with the result buffer first (the console's order) returns it too");
        check(answered == &console_order, "and answers the buffer");
        check(vcall<std::uint64_t>(resource, kResourceGetGpuVirtualAddress) == kFakeResourceVa,
              "ID3D12Resource::GetGPUVirtualAddress (slot 11) answers the host resource's address in RAX");
        vcall<ULONG>(resource, kRelease);
    }

    // The list's heap table: the heap proxy in the array has to reach the host list as the host heap.
    FakeList* const real = fake->last_list;
    if (list && real) {
        check(set_heaps == 32 && set_table == 36, "the console slots of the heap table are 32 and 36");
        void* heaps[1] = {heap};
        std::printf("     entering the list's slots %u (SetDescriptorHeaps) and %u (SetGraphicsRootDescriptorTable)\n", set_heaps, set_table);
        std::fflush(stdout);
        vcall<void>(list, set_heaps, UINT(1), static_cast<void* const*>(heaps));
        check(real->set_heaps_calls == 1 && real->seen_heap_count == 1, "SetDescriptorHeaps reached the fake list with one heap");
        check(real->seen_heaps[0] == static_cast<ID3D12DescriptorHeap*>(host), "it saw the host heap, not the proxy");
        check(heaps[0] == heap, "the title's own array was not written");
        vcall<void>(list, set_table, UINT(0), std::uint64_t(gpu));
        check(real->table_calls == 1 && real->seen_table_index == 0, "SetGraphicsRootDescriptorTable reached the fake list with root parameter 0");
        info(real->seen_table_base == kFakeGpuStart, "the GPU handle the host list got is the fake heap's start");

        // Render targets (console slot 50): the title's handles are translated into a copy, the title's own array is left alone.
        constexpr unsigned kConsoleOMSetRenderTargets = 50, kConsoleClearDepthStencilView = 51;
        D3D12_CPU_DESCRIPTOR_HANDLE rtvs[2] = {{static_cast<SIZE_T>(cpu)}, {static_cast<SIZE_T>(cpu + stride)}};
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = {static_cast<SIZE_T>(cpu + 3 * std::uint64_t{stride})};
        std::printf("     entering the list's slots 50 (OMSetRenderTargets) and 51 (ClearDepthStencilView, the depth is a float)\n");
        std::fflush(stdout);
        vcall<void>(list, kConsoleOMSetRenderTargets, UINT(2), static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(rtvs), BOOL(FALSE),
                    static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(&dsv));
        check(real->set_targets_calls == 1 && real->seen_target_count == 2 && real->seen_targets_single == FALSE,
              "OMSetRenderTargets (slot 50) reached the fake list with two targets");
        check(real->seen_targets[0] == kFakeCpuStart && real->seen_targets[1] == kFakeCpuStart + stride &&
                  real->seen_target_dsv == kFakeCpuStart + 3 * stride,
              "its target and depth handles are descriptors 0, 1 and 3 of the fake heap, whatever handles the title was told");
        check(rtvs[0].ptr == cpu && rtvs[1].ptr == cpu + stride && dsv.ptr == cpu + 3 * std::uint64_t{stride},
              "the title's own handle arrays were not written");

        // The fourth argument is a float: XMM3 in the Win64 frame; the stencil, the rect count and the rects follow on the stack.
        D3D12_RECT rect{1, 2, 3, 4};
        vcall<void>(list, kConsoleClearDepthStencilView, std::uint64_t(dsv.ptr), UINT(D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL),
                    0.25f, std::uint8_t(7), UINT(1), static_cast<const D3D12_RECT*>(&rect));
        check(real->clear_dsv_calls == 1, "ClearDepthStencilView (slot 51) reached the fake list");
        check(real->seen_clear_depth == 0.25f, "its depth arrived as 0.25 (the float travels in XMM3)");
        check(real->seen_clear_stencil == 7 && real->seen_clear_flags == (D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL),
              "its stencil and flags arrived");
        check(real->seen_clear_rect_count == 1 && real->seen_clear_rect_right == 3, "its rectangle arrived (count and pointer from the stack)");
        check(real->seen_clear_dsv == kFakeCpuStart + 3 * stride, "its view is descriptor 3 of the fake heap");
    }

    vcall<ULONG>(heap, kRelease);
    std::printf("---- descriptor heaps done ----\n");
    std::fflush(stdout);
}

// The commands that move data or order access, entered through the console slots that keep the PC order and the console's ExecuteIndirect:
// Dispatch (PC 14), CopyBufferRegion (15), CopyResource (17), CopyTextureRegion (16), the legacy ResourceBarrier (26) and ExecuteIndirect
// (59). They name resources (ExecuteIndirect also a command signature) that the title holds as the COM layer's proxies: the host list has
// to be given the host objects, the struct and the array a call carries have to reach it as copies (the title's own stay as they are),
// and every other word has to arrive as the title wrote it, the stack words among them. None of these slots had been entered below the
// title before; the unit tests of the COM layer call their typed handlers with fabricated frames.
void run_list_copies(void* device, FakeDevice* fake, void* list, void* signature) {
    const unsigned s_dispatch = console_slot_of(14), s_copy_buffer = console_slot_of(15), s_copy_texture = console_slot_of(16),
                   s_copy_resource = console_slot_of(17), s_barrier = console_slot_of(26), s_indirect = console_slot_of(59);
    std::printf("---- data movement and ordering: Dispatch, the copies, the legacy ResourceBarrier, ExecuteIndirect ----\n");
    std::printf("     console slots of Dispatch, CopyBufferRegion, CopyTextureRegion, CopyResource, ResourceBarrier, ExecuteIndirect: "
                "%u %u %u %u %u %u\n",
                s_dispatch, s_copy_buffer, s_copy_texture, s_copy_resource, s_barrier, s_indirect);
    std::fflush(stdout);
    check(s_dispatch && s_copy_buffer && s_copy_texture && s_copy_resource && s_barrier && s_indirect,
          "the console list has a slot for each of the six PC methods");

    FakeList* const real = fake->last_list;
    void* const a = make_resource(device);
    ID3D12Resource* const host_a = static_cast<ID3D12Resource*>(fake->last_resource);
    void* const b = make_resource(device);
    ID3D12Resource* const host_b = static_cast<ID3D12Resource*>(fake->last_resource);
    const bool ready = real && a && b && host_a && host_b && host_a != host_b;
    check(ready, "two resources are made through slot 27 for the commands below");
    if (ready) {
        check(reinterpret_cast<ID3D12Resource*>(a) != host_a && reinterpret_cast<ID3D12Resource*>(b) != host_b,
              "what the title holds for them are proxies, not the fake's objects");
        ID3D12Resource* const held_a = reinterpret_cast<ID3D12Resource*>(a);
        ID3D12Resource* const held_b = reinterpret_cast<ID3D12Resource*>(b);

        // Dispatch: three words, nothing to translate.
        std::printf("     entering the list's Dispatch\n");
        std::fflush(stdout);
        vcall<void>(list, s_dispatch, std::uint64_t(7), std::uint64_t(3), std::uint64_t(1));
        check(real->dispatch_calls == 1 && real->dispatch_x == 7 && real->dispatch_y == 3 && real->dispatch_z == 1,
              "Dispatch(7, 3, 1) reached the fake list");

        // CopyBufferRegion: two proxies, and three more words of which the last two travel on the stack.
        std::printf("     entering the list's CopyBufferRegion\n");
        std::fflush(stdout);
        vcall<void>(list, s_copy_buffer, reinterpret_cast<std::uint64_t>(a), std::uint64_t(0x100), reinterpret_cast<std::uint64_t>(b),
                    std::uint64_t(0x2000), std::uint64_t(0x4000));
        check(real->copy_buffer_calls == 1, "CopyBufferRegion reached the fake list");
        check(real->copy_buffer_dst == host_a && real->copy_buffer_src == host_b,
              "its destination and source are the host objects, in the order the title gave them");
        check(real->copy_buffer_dst_offset == 0x100 && real->copy_buffer_src_offset == 0x2000 && real->copy_buffer_bytes == 0x4000,
              "its two offsets and its size arrived (the last two from the stack)");

        // CopyResource: the same two, swapped, so that a mix-up of the order shows.
        std::printf("     entering the list's CopyResource\n");
        std::fflush(stdout);
        vcall<void>(list, s_copy_resource, reinterpret_cast<std::uint64_t>(b), reinterpret_cast<std::uint64_t>(a));
        check(real->copy_resource_calls == 1 && real->copy_resource_dst == host_b && real->copy_resource_src == host_a,
              "CopyResource(b, a) reached the fake list with the host objects in that order");

        // CopyTextureRegion: the resources are inside two structs the title owns; the host list must be given copies that name the host objects.
        std::printf("     entering the list's CopyTextureRegion: a subresource and a placed footprint, with a box\n");
        std::fflush(stdout);
        D3D12_TEXTURE_COPY_LOCATION dst_loc{};
        dst_loc.pResource = held_a;
        dst_loc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        dst_loc.SubresourceIndex = 3;
        D3D12_TEXTURE_COPY_LOCATION src_loc{};
        src_loc.pResource = held_b;
        src_loc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src_loc.PlacedFootprint.Offset = 0x1000;
        src_loc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        src_loc.PlacedFootprint.Footprint.Width = 64;
        src_loc.PlacedFootprint.Footprint.Height = 32;
        src_loc.PlacedFootprint.Footprint.Depth = 1;
        src_loc.PlacedFootprint.Footprint.RowPitch = 256;
        const D3D12_BOX box{0, 0, 0, 64, 32, 1};
        vcall<void>(list, s_copy_texture, static_cast<const D3D12_TEXTURE_COPY_LOCATION*>(&dst_loc), std::uint64_t(16), std::uint64_t(32),
                    std::uint64_t(0), static_cast<const D3D12_TEXTURE_COPY_LOCATION*>(&src_loc), &box);
        check(real->copy_texture_calls == 1, "CopyTextureRegion reached the fake list");
        check(real->copy_texture_dst == host_a && real->copy_texture_src == host_b,
              "the resources inside the two locations are the host objects, not the title's proxies");
        check(real->copy_texture_dst_ptr != &dst_loc && real->copy_texture_src_ptr != &src_loc,
              "the host list was given copies of the locations, not the title's structs");
        check(dst_loc.pResource == held_a && src_loc.pResource == held_b, "the title's own structs still name its proxies");
        check(real->copy_texture_dst_type == D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX && real->copy_texture_dst_subresource == 3 &&
                  real->copy_texture_src_type == D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT && real->copy_texture_src_offset == 0x1000 &&
                  real->copy_texture_src_row_pitch == 256,
              "the locations' other fields came through (subresource 3, footprint offset 0x1000 and pitch 256)");
        check(real->copy_texture_x == 16 && real->copy_texture_y == 32 && real->copy_texture_z == 0 && real->copy_texture_box_right == 64,
              "the destination corner and the source box came through");

        // The legacy ResourceBarrier: an array of 32-byte records, each naming its resource inside.
        std::printf("     entering the list's ResourceBarrier: a transition, a UAV barrier and an aliasing barrier\n");
        std::fflush(stdout);
        D3D12_RESOURCE_BARRIER barriers[3] = {};
        barriers[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barriers[0].Transition.pResource = held_a;
        barriers[0].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barriers[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
        barriers[0].Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        barriers[1].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        barriers[1].UAV.pResource = held_b;
        barriers[2].Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
        barriers[2].Aliasing.pResourceBefore = held_a;
        barriers[2].Aliasing.pResourceAfter = held_b;
        vcall<void>(list, s_barrier, UINT(3), static_cast<const D3D12_RESOURCE_BARRIER*>(barriers));
        check(real->legacy_barrier_calls == 1 && real->legacy_barrier_count == 3, "ResourceBarrier reached the fake list with three barriers");
        check(real->legacy_barrier_array != nullptr && real->legacy_barrier_array != barriers,
              "the host list was given a copy of the array, not the title's");
        check(real->legacy_barriers[0].type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION &&
                  real->legacy_barriers[1].type == D3D12_RESOURCE_BARRIER_TYPE_UAV &&
                  real->legacy_barriers[2].type == D3D12_RESOURCE_BARRIER_TYPE_ALIASING,
              "the three barriers arrived in order, with their types");
        check(real->legacy_barriers[0].resource == host_a && real->legacy_barriers[1].resource == host_b &&
                  real->legacy_barriers[2].resource == host_a && real->legacy_barriers[2].after_resource == host_b,
              "the resources of the transition, the UAV and the aliasing barrier are the host objects");
        check(real->legacy_barriers[0].subresource == D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES &&
                  real->legacy_barriers[0].before == D3D12_RESOURCE_STATE_COPY_DEST &&
                  real->legacy_barriers[0].after == D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
              "the transition's subresource and states came through");
        check(barriers[0].Transition.pResource == held_a && barriers[1].UAV.pResource == held_b &&
                  barriers[2].Aliasing.pResourceBefore == held_a && barriers[2].Aliasing.pResourceAfter == held_b,
              "the title's own array still names its proxies");

        // ExecuteIndirect: a command signature and up to two buffers, the last four words on the stack; then once more without the count buffer.
        if (signature && s_indirect && fake->last_signature) {
            std::printf("     entering the list's ExecuteIndirect: with a count buffer, then without\n");
            std::fflush(stdout);
            ID3D12CommandSignature* const host_signature = static_cast<ID3D12CommandSignature*>(fake->last_signature);
            vcall<void>(list, s_indirect, reinterpret_cast<std::uint64_t>(signature), UINT(5), reinterpret_cast<std::uint64_t>(a),
                        std::uint64_t(0x40), reinterpret_cast<std::uint64_t>(b), std::uint64_t(0x80));
            check(real->indirect_calls == 1, "ExecuteIndirect reached the fake list");
            check(real->indirect_signature == host_signature, "its command signature is the host object, not the title's proxy");
            check(real->indirect_args == host_a && real->indirect_count == host_b, "its argument and count buffers are the host objects");
            check(real->indirect_max == 5 && real->indirect_args_offset == 0x40 && real->indirect_count_offset == 0x80,
                  "its maximum count and the two offsets arrived (the offsets from the stack)");
            vcall<void>(list, s_indirect, reinterpret_cast<std::uint64_t>(signature), UINT(9), reinterpret_cast<std::uint64_t>(b),
                        std::uint64_t(0x10), std::uint64_t(0), std::uint64_t(0));
            check(real->indirect_calls == 2 && real->indirect_args == host_b && real->indirect_count == nullptr && real->indirect_max == 9,
                  "with no count buffer the host list is given none (a null stays a null)");
        } else {
            check(false, "ExecuteIndirect: the command signature of the earlier phase is missing");
        }
    }
    if (a) vcall<ULONG>(a, kRelease);
    if (b) vcall<ULONG>(b, kRelease);
    std::printf("---- data movement and ordering done ----\n");
    std::fflush(stdout);
}

// The state a list is given between its draws, the memory a title writes its constants into and the clears, entered through the console slots:
// DrawIndexedInstanced (PC 13), the primitive topology (20), the viewports (21), the scissor rectangles (22), the blend factor (23), the stencil
// reference (24), the root constants (34 and 36), the six root descriptor setters (37 to 42), the index and vertex buffers (43 and 44), the
// stream-output targets (45), the clears of a render target (48) and of an unordered access view (49 and 50), and AllocateUploadMemory (console
// slot 148, which has no PC method). Every one of them is what a title calls many times per frame, and none had been entered below the title.
//
// The upload arena is the path of every constant buffer a title fills: the title asks the list for memory, writes into the pointer it gets, and
// hands that pointer to a root descriptor setter or puts it in a view as if it were a GPU address. The proxy answers with pointers into a host
// buffer it maps, and has to turn each such pointer into that buffer's device address (plus the offset) before the host list sees it, in the root
// setters and in the views alike. An address that is no arena pointer (a real resource's) has to pass unchanged, and the views the title builds
// are copied for that, never written.
void run_list_state(void* device, FakeDevice* fake, void* list) {
    constexpr unsigned kConsoleAllocateUpload = 148;
    constexpr unsigned kDeviceCreateDescriptorHeap = 14, kDeviceGetDescriptorHandleIncrementSize = 15;
    constexpr unsigned kHeapGetCpuStart = 9, kHeapGetGpuStart = 10;
    const unsigned s_draw_indexed = console_slot_of(13), s_topology = console_slot_of(20), s_viewports = console_slot_of(21),
                   s_scissors = console_slot_of(22), s_blend = console_slot_of(23), s_stencil = console_slot_of(24),
                   s_constant = console_slot_of(34), s_constants = console_slot_of(36), s_index = console_slot_of(43),
                   s_vertex = console_slot_of(44), s_stream = console_slot_of(45), s_clear_rtv = console_slot_of(48),
                   s_clear_uav_uint = console_slot_of(49), s_clear_uav_float = console_slot_of(50);
    unsigned s_root_va[6];
    for (unsigned i = 0; i < 6; ++i) s_root_va[i] = console_slot_of(37 + i);
    std::printf("---- the list's state setters, root bindings, upload memory and clears ----\n");
    std::printf("     console slots: DrawIndexedInstanced %u, topology %u, viewports %u, scissors %u, blend factor %u, stencil ref %u, "
                "root constant %u and constants %u, root views %u..%u, index buffer %u, vertex buffers %u, stream targets %u, "
                "clear render target %u, clear UAV %u and %u\n",
                s_draw_indexed, s_topology, s_viewports, s_scissors, s_blend, s_stencil, s_constant, s_constants, s_root_va[0],
                s_root_va[5], s_index, s_vertex, s_stream, s_clear_rtv, s_clear_uav_uint, s_clear_uav_float);
    std::fflush(stdout);
    check(s_draw_indexed && s_topology && s_viewports && s_scissors && s_blend && s_stencil && s_constant && s_constants && s_index &&
              s_vertex && s_stream && s_clear_rtv && s_clear_uav_uint && s_clear_uav_float,
          "the console list has a slot for each of these PC methods");
    check(s_root_va[0] == 41 && s_root_va[1] == 42 && s_root_va[2] == 43 && s_root_va[3] == 44 && s_root_va[4] == 45 && s_root_va[5] == 46,
          "the six root descriptor setters are the console's slots 41 to 46 (the ones the proxy translates upload addresses in)");

    FakeList* const real = fake->last_list;
    if (!real || !list) {
        check(false, "the list of the earlier phase is missing");
        return;
    }

    // ---- the plain state: the words arrive as the title wrote them ----
    std::printf("     entering the list's DrawIndexedInstanced, IASetPrimitiveTopology and OMSetStencilRef\n");
    std::fflush(stdout);
    vcall<void>(list, s_draw_indexed, UINT(36), UINT(3), UINT(6), INT(-4), UINT(2));
    check(real->draw_indexed_calls == 1 && real->seen_di_count == 36 && real->seen_di_instances == 3 && real->seen_di_first_index == 6,
          "DrawIndexedInstanced(36, 3, 6, ...) reached the fake list with its first three words");
    check(real->seen_di_base_vertex == -4 && real->seen_di_first_instance == 2,
          "its base vertex arrived as -4 (a signed word) and its first instance as 2 (from the stack)");
    vcall<void>(list, s_topology, std::uint64_t(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP));
    check(real->topology_calls == 1 && real->seen_topology == D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP,
          "IASetPrimitiveTopology(TRIANGLESTRIP) reached the fake list");
    vcall<void>(list, s_stencil, UINT(0x7F));
    check(real->stencil_ref_calls == 1 && real->seen_stencil_ref == 0x7F, "OMSetStencilRef(0x7F) reached the fake list");

    std::printf("     entering the list's RSSetViewports, RSSetScissorRects and OMSetBlendFactor\n");
    std::fflush(stdout);
    D3D12_VIEWPORT viewports[2] = {{0.0f, 0.0f, 1920.0f, 1080.0f, 0.0f, 1.0f}, {10.0f, 20.0f, 640.0f, 360.0f, 0.25f, 0.75f}};
    vcall<void>(list, s_viewports, UINT(2), static_cast<const D3D12_VIEWPORT*>(viewports));
    check(real->viewport_calls == 1 && real->seen_viewport_count == 2, "RSSetViewports reached the fake list with two viewports");
    check(real->seen_viewports[0].TopLeftX == 0.0f && real->seen_viewports[0].Width == 1920.0f && real->seen_viewports[0].Height == 1080.0f &&
              real->seen_viewports[0].MinDepth == 0.0f && real->seen_viewports[0].MaxDepth == 1.0f,
          "the first viewport arrived with its six floats");
    check(real->seen_viewports[1].TopLeftX == 10.0f && real->seen_viewports[1].TopLeftY == 20.0f && real->seen_viewports[1].Width == 640.0f &&
              real->seen_viewports[1].Height == 360.0f && real->seen_viewports[1].MinDepth == 0.25f && real->seen_viewports[1].MaxDepth == 0.75f,
          "the second viewport arrived with its six floats");
    D3D12_RECT scissors[2] = {{0, 0, 1920, 1080}, {5, 6, 7, 8}};
    vcall<void>(list, s_scissors, UINT(2), static_cast<const D3D12_RECT*>(scissors));
    check(real->scissor_calls == 1 && real->seen_scissor_count == 2 && real->seen_scissors[0].right == 1920 &&
              real->seen_scissors[0].bottom == 1080 && real->seen_scissors[1].left == 5 && real->seen_scissors[1].top == 6 &&
              real->seen_scissors[1].right == 7 && real->seen_scissors[1].bottom == 8,
          "RSSetScissorRects reached the fake list with two rectangles");
    const FLOAT blend[4] = {0.125f, 0.25f, 0.5f, 1.0f};
    vcall<void>(list, s_blend, static_cast<const FLOAT*>(blend));
    check(real->blend_calls == 1 && !real->seen_blend_null && real->seen_blend[0] == 0.125f && real->seen_blend[1] == 0.25f &&
              real->seen_blend[2] == 0.5f && real->seen_blend[3] == 1.0f,
          "OMSetBlendFactor reached the fake list with its four floats");
    vcall<void>(list, s_blend, static_cast<const FLOAT*>(nullptr));
    check(real->blend_calls == 2 && real->seen_blend_null, "a null blend factor (the pipeline's own) stays null");

    std::printf("     entering the list's SetGraphicsRoot32BitConstant and SetGraphicsRoot32BitConstants\n");
    std::fflush(stdout);
    vcall<void>(list, s_constant, UINT(3), UINT(0xDEADBEEF), UINT(2));
    check(real->root_constant_calls == 1 && real->seen_root_constant_index == 3 && real->seen_root_constant_value == 0xDEADBEEFu &&
              real->seen_root_constant_offset == 2,
          "SetGraphicsRoot32BitConstant(3, 0xDEADBEEF, 2) reached the fake list");
    const UINT words[4] = {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
    vcall<void>(list, s_constants, UINT(4), UINT(3), static_cast<const void*>(words), UINT(1));
    check(real->root_constants_calls == 1 && real->seen_root_constants_index == 4 && real->seen_root_constants_count == 3 &&
              real->seen_root_constants_offset == 1,
          "SetGraphicsRoot32BitConstants(4, 3, ..., 1) reached the fake list with its index, count and offset");
    check(real->seen_root_constants[0] == 0x11111111u && real->seen_root_constants[1] == 0x22222222u &&
              real->seen_root_constants[2] == 0x33333333u,
          "the three words behind the pointer arrived");

    // ---- the upload arena: AllocateUploadMemory, then the addresses it handed out in the root setters and in the views ----
    std::printf("     entering the list's AllocateUploadMemory (console slot %u): two allocations\n", kConsoleAllocateUpload);
    std::fflush(stdout);
    const unsigned committed_before = fake->committed_calls;
    const std::uint64_t first = vcall<std::uint64_t>(list, kConsoleAllocateUpload, std::uint64_t(100), std::uint64_t(16));
    FakeResource* const chunk = fake->last_resource;
    check(first != 0, "AllocateUploadMemory(100, 16) answers a pointer");
    check(fake->committed_calls == committed_before + 1 && fake->seen_committed_heap_type == D3D12_HEAP_TYPE_UPLOAD && chunk &&
              chunk->desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER,
          "the proxy made one buffer in an UPLOAD heap through the host device for it");
    check(chunk && chunk->maps == 1 && chunk->backing && first == reinterpret_cast<std::uint64_t>(chunk->backing),
          "the pointer is the start of the memory the host buffer maps");
    const std::uint64_t second = vcall<std::uint64_t>(list, kConsoleAllocateUpload, std::uint64_t(256), std::uint64_t(256));
    check(second == first + 256 && fake->committed_calls == committed_before + 1,
          "a second allocation, aligned to 256, follows in the same chunk (the chunk's offset 256) and makes no new buffer");
    if (!chunk || !chunk->backing || !first || second != first + 256) {
        check(false, "the arena's first chunk is not as expected: the rest of this phase needs it");
        return;
    }
    std::memset(reinterpret_cast<void*>(first), 0xAB, 100);
    check(chunk->backing[0] == 0xAB && chunk->backing[99] == 0xAB, "what the title writes through the pointer lands in the memory the host buffer maps");
    const std::uint64_t base = reinterpret_cast<std::uint64_t>(chunk->backing);
    const auto device_va = [base](std::uint64_t pointer) { return kFakeResourceVa + (pointer - base); };
    const std::uint64_t plain_va = kFakeResourceVa + 0x2000;  // a resource's address the title holds: no arena pointer

    std::printf("     entering the six root descriptor setters (console slots 41 to 46) with an arena pointer, then a plain address\n");
    std::fflush(stdout);
    for (unsigned i = 0; i < 6; ++i) vcall<void>(list, s_root_va[i], UINT(i + 1), second);
    bool all_arena = true;
    for (unsigned i = 0; i < 6; ++i)
        all_arena = all_arena && real->root_va[i].calls == 1 && real->root_va[i].index == i + 1 && real->root_va[i].va == device_va(second);
    check(all_arena, "each of the six root descriptor setters handed the host list the buffer's device address of the arena pointer (+256)");
    for (unsigned i = 0; i < 6; ++i) vcall<void>(list, s_root_va[i], UINT(i + 10), plain_va);
    bool all_plain = true;
    for (unsigned i = 0; i < 6; ++i)
        all_plain = all_plain && real->root_va[i].calls == 2 && real->root_va[i].index == i + 10 && real->root_va[i].va == plain_va;
    check(all_plain, "and each passed an address that is no arena pointer on unchanged");

    std::printf("     entering the list's IASetIndexBuffer, IASetVertexBuffers and SOSetTargets\n");
    std::fflush(stdout);
    D3D12_INDEX_BUFFER_VIEW index_view{};
    index_view.BufferLocation = first + 0x10;
    index_view.SizeInBytes = 96;
    index_view.Format = DXGI_FORMAT_R16_UINT;
    vcall<void>(list, s_index, static_cast<const D3D12_INDEX_BUFFER_VIEW*>(&index_view));
    check(real->index_buffer_calls == 1 && !real->seen_index_view_null, "IASetIndexBuffer reached the fake list with a view");
    check(real->seen_index_view.BufferLocation == device_va(first + 0x10) && real->seen_index_view.SizeInBytes == 96 &&
              real->seen_index_view.Format == DXGI_FORMAT_R16_UINT,
          "the view's arena address became the buffer's device address; its size and format came through");
    check(real->seen_index_view_ptr != &index_view && index_view.BufferLocation == first + 0x10,
          "the host list was given a copy of the view; the title's own still holds the address it wrote");
    vcall<void>(list, s_index, static_cast<const D3D12_INDEX_BUFFER_VIEW*>(nullptr));
    check(real->index_buffer_calls == 2 && real->seen_index_view_null, "a null view (no index buffer) stays null");

    D3D12_VERTEX_BUFFER_VIEW vertex_views[2] = {};
    vertex_views[0].BufferLocation = second;
    vertex_views[0].SizeInBytes = 4096;
    vertex_views[0].StrideInBytes = 32;
    vertex_views[1].BufferLocation = plain_va;
    vertex_views[1].SizeInBytes = 1024;
    vertex_views[1].StrideInBytes = 12;
    vcall<void>(list, s_vertex, UINT(1), UINT(2), static_cast<const D3D12_VERTEX_BUFFER_VIEW*>(vertex_views));
    check(real->vertex_buffer_calls == 1 && real->seen_vb_start == 1 && real->seen_vb_count == 2,
          "IASetVertexBuffers(1, 2, ...) reached the fake list");
    check(real->seen_vb[0].BufferLocation == device_va(second) && real->seen_vb[1].BufferLocation == plain_va,
          "the arena address in the first view became the buffer's device address; the plain one passed unchanged");
    check(real->seen_vb[0].SizeInBytes == 4096 && real->seen_vb[0].StrideInBytes == 32 && real->seen_vb[1].SizeInBytes == 1024 &&
              real->seen_vb[1].StrideInBytes == 12,
          "the sizes and strides of both views came through");
    check(real->seen_vb_ptr != vertex_views && vertex_views[0].BufferLocation == second && vertex_views[1].BufferLocation == plain_va,
          "the host list was given a copy of the array; the title's own still holds what it wrote");

    D3D12_STREAM_OUTPUT_BUFFER_VIEW stream{};
    stream.BufferLocation = first + 0x20;
    stream.SizeInBytes = 512;
    stream.BufferFilledSizeLocation = first + 0x40;
    vcall<void>(list, s_stream, UINT(0), UINT(1), static_cast<const D3D12_STREAM_OUTPUT_BUFFER_VIEW*>(&stream));
    check(real->stream_target_calls == 1 && real->seen_so_start == 0 && real->seen_so_count == 1 &&
              real->seen_so.BufferLocation == device_va(first + 0x20) && real->seen_so.SizeInBytes == 512 &&
              real->seen_so.BufferFilledSizeLocation == device_va(first + 0x40),
          "SOSetTargets reached the fake list with both addresses of its view translated");
    check(real->seen_so_ptr != &stream && stream.BufferLocation == first + 0x20 && stream.BufferFilledSizeLocation == first + 0x40,
          "the host list was given a copy of the view; the title's own is as it was");

    // ---- the clears: the descriptor handles are translated (here a heap of the fake's), the resource is the host's ----
    std::printf("     entering the list's ClearRenderTargetView and ClearUnorderedAccessViewUint/Float\n");
    std::fflush(stdout);
    D3D12_DESCRIPTOR_HEAP_DESC rtv_desc{};
    rtv_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rtv_desc.NumDescriptors = 2;
    void* rtv_heap = nullptr;
    HRESULT hr = vcall<HRESULT>(device, kDeviceCreateDescriptorHeap, &rtv_desc, &__uuidof(ID3D12DescriptorHeap), &rtv_heap);
    check(SUCCEEDED(hr) && rtv_heap != nullptr, "a render target heap is made through slot 14");
    D3D12_DESCRIPTOR_HEAP_DESC uav_desc{};
    uav_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    uav_desc.NumDescriptors = 2;
    uav_desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    void* uav_heap = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreateDescriptorHeap, &uav_desc, &__uuidof(ID3D12DescriptorHeap), &uav_heap);
    check(SUCCEEDED(hr) && uav_heap != nullptr, "a shader-visible heap for the unordered access views is made through slot 14");
    void* const target = make_resource(device);
    ID3D12Resource* const host_target = static_cast<ID3D12Resource*>(fake->last_resource);
    check(target != nullptr && host_target != nullptr, "a resource to clear is made through slot 27");
    if (rtv_heap && uav_heap && target && host_target) {
        const std::uint64_t rtv_cpu = vcall<std::uint64_t>(rtv_heap, kHeapGetCpuStart);
        const UINT rtv_stride = vcall<UINT>(device, kDeviceGetDescriptorHandleIncrementSize, std::uint64_t(rtv_desc.Type));
        const FLOAT color[4] = {0.0f, 0.5f, 1.0f, 0.25f};
        D3D12_RECT clear_rect{1, 2, 3, 4};
        vcall<void>(list, s_clear_rtv, std::uint64_t(rtv_cpu + rtv_stride), static_cast<const FLOAT*>(color), UINT(1),
                    static_cast<const D3D12_RECT*>(&clear_rect));
        check(real->clear_rtv_calls == 1, "ClearRenderTargetView reached the fake list");
        check(real->seen_clear_rtv == kFakeCpuStart + rtv_stride, "its view is descriptor 1 of the fake heap, whatever handle the title was told");
        check(real->seen_clear_rtv_color[0] == 0.0f && real->seen_clear_rtv_color[1] == 0.5f && real->seen_clear_rtv_color[2] == 1.0f &&
                  real->seen_clear_rtv_color[3] == 0.25f,
              "its four colour floats arrived");
        check(real->seen_clear_rtv_rect_count == 1 && real->seen_clear_rtv_rect_bottom == 4, "its rectangle arrived (count and pointer)");

        const std::uint64_t uav_cpu = vcall<std::uint64_t>(uav_heap, kHeapGetCpuStart);
        const std::uint64_t uav_gpu = vcall<std::uint64_t>(uav_heap, kHeapGetGpuStart);
        const UINT uav_stride = vcall<UINT>(device, kDeviceGetDescriptorHandleIncrementSize, std::uint64_t(uav_desc.Type));
        const UINT uint_values[4] = {1, 2, 3, 4};
        vcall<void>(list, s_clear_uav_uint, std::uint64_t(uav_gpu + uav_stride), std::uint64_t(uav_cpu + uav_stride), target,
                    static_cast<const UINT*>(uint_values), UINT(0), static_cast<const D3D12_RECT*>(nullptr));
        check(real->clear_uav_calls == 1 && !real->seen_clear_uav_float, "ClearUnorderedAccessViewUint reached the fake list");
        check(real->seen_clear_uav_resource == host_target, "its resource is the host object, not the title's proxy");
        check(real->seen_clear_uav_cpu == kFakeCpuStart + uav_stride, "its CPU handle is descriptor 1 of the fake heap, whatever handle the title was told");
        check(real->seen_clear_uav_gpu == uav_gpu + uav_stride, "its GPU handle stayed the one the title passed");
        check(real->seen_clear_uav_values[0] == 1 && real->seen_clear_uav_values[1] == 2 && real->seen_clear_uav_values[2] == 3 &&
                  real->seen_clear_uav_values[3] == 4 && real->seen_clear_uav_rect_count == 0,
              "its four values arrived, and no rectangles");
        const FLOAT float_values[4] = {0.5f, 1.5f, 2.5f, 3.5f};
        vcall<void>(list, s_clear_uav_float, std::uint64_t(uav_gpu), std::uint64_t(uav_cpu), target, static_cast<const FLOAT*>(float_values),
                    UINT(0), static_cast<const D3D12_RECT*>(nullptr));
        check(real->clear_uav_calls == 2 && real->seen_clear_uav_float && real->seen_clear_uav_resource == host_target &&
                  real->seen_clear_uav_cpu == kFakeCpuStart && std::memcmp(real->seen_clear_uav_values, float_values, sizeof(float_values)) == 0,
              "ClearUnorderedAccessViewFloat reached the fake list with the host resource, descriptor 0 and its four floats");
    }
    if (target) vcall<ULONG>(target, kRelease);
    if (rtv_heap) vcall<ULONG>(rtv_heap, kRelease);
    if (uav_heap) vcall<ULONG>(uav_heap, kRelease);
    std::printf("---- the list's state setters, root bindings, upload memory and clears done ----\n");
    std::fflush(stdout);
}

// The descriptors a title writes besides constant buffer and shader resource views, entered through the device's own slots: the unordered access
// view (19), the render target view (20), the depth stencil view (21), the sampler (22), CopyDescriptors (23) with its arrays of handles and
// sizes, CopyDescriptorsSimple (24), and the residency calls MakeResident and Evict (34, 35), which take an array of the title's proxies.
// A title makes these thousands of times per frame. The views name resources the title holds as the COM layer's proxies (the unordered access
// view two of them, the second one optional): the host device has to be given the host objects. Every handle ends up in the host's heap, and
// what the title wrote (a description, none at all, an array that holds its size or none) has to arrive as it was.
void run_device_views(void* device, FakeDevice* fake) {
    constexpr unsigned kDeviceCreateDescriptorHeap = 14, kDeviceGetDescriptorHandleIncrementSize = 15;
    constexpr unsigned kDeviceCreateUav = 19, kDeviceCreateRtv = 20, kDeviceCreateDsv = 21, kDeviceCreateSampler = 22;
    constexpr unsigned kDeviceCopyDescriptors = 23, kDeviceCopyDescriptorsSimple = 24, kDeviceMakeResident = 34, kDeviceEvict = 35;
    constexpr unsigned kHeapGetCpuStart = 9;
    std::printf("---- views, samplers, descriptor copies and residency through the device's slots 19 to 24, 34 and 35 ----\n");
    std::fflush(stdout);

    const auto make_heap = [&](D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count) {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = count;
        void* heap = nullptr;
        std::printf("     entering slot 14 (CreateDescriptorHeap) for heap type %d\n", static_cast<int>(type));
        std::fflush(stdout);
        const HRESULT hr = vcall<HRESULT>(device, kDeviceCreateDescriptorHeap, &desc, &__uuidof(ID3D12DescriptorHeap), &heap);
        return SUCCEEDED(hr) ? heap : nullptr;
    };
    void* const rtv_heap = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2);
    void* const dsv_heap = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1);
    void* const res_heap = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 8);
    void* const sampler_heap = make_heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 2);
    void* const a = make_resource(device);
    ID3D12Resource* const host_a = static_cast<ID3D12Resource*>(fake->last_resource);
    void* const b = make_resource(device);
    ID3D12Resource* const host_b = static_cast<ID3D12Resource*>(fake->last_resource);
    const bool ready = rtv_heap && dsv_heap && res_heap && sampler_heap && a && b && host_a && host_b && host_a != host_b;
    check(ready, "four heaps (render target, depth stencil, resources, samplers) and two resources are made for the views");
    if (ready) {
        const auto cpu_start = [](void* heap) { return vcall<std::uint64_t>(heap, kHeapGetCpuStart); };
        const auto stride_of = [&](D3D12_DESCRIPTOR_HEAP_TYPE type) {
            return vcall<UINT>(device, kDeviceGetDescriptorHandleIncrementSize, std::uint64_t(type));
        };
        const std::uint64_t rtv_cpu = cpu_start(rtv_heap), dsv_cpu = cpu_start(dsv_heap), res_cpu = cpu_start(res_heap),
                            sampler_cpu = cpu_start(sampler_heap);
        const UINT rtv_stride = stride_of(D3D12_DESCRIPTOR_HEAP_TYPE_RTV), res_stride = stride_of(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV),
                   sampler_stride = stride_of(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

        // ---- the render target view (slot 20): a resource, a description or none, a handle ----
        std::printf("     entering slots 20 (CreateRenderTargetView) and 21 (CreateDepthStencilView)\n");
        std::fflush(stdout);
        D3D12_RENDER_TARGET_VIEW_DESC rtv{};
        rtv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        rtv.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
        rtv.Texture2D.MipSlice = 2;
        vcall<void>(device, kDeviceCreateRtv, a, static_cast<const D3D12_RENDER_TARGET_VIEW_DESC*>(&rtv), std::uint64_t(rtv_cpu + rtv_stride));
        check(fake->rtv_calls == 1 && fake->seen_rtv_resource == host_a, "CreateRenderTargetView (slot 20) got the host resource, not the title's proxy");
        check(fake->seen_rtv_dest == kFakeCpuStart + rtv_stride, "its destination is descriptor 1 of the fake heap, whatever handle the title was told");
        check(fake->seen_rtv_desc_given && fake->seen_rtv_format == DXGI_FORMAT_R8G8B8A8_UNORM && fake->seen_rtv_mip == 2,
              "its description arrived (format and mip slice)");
        vcall<void>(device, kDeviceCreateRtv, b, static_cast<const D3D12_RENDER_TARGET_VIEW_DESC*>(nullptr), std::uint64_t(rtv_cpu));
        check(fake->rtv_calls == 2 && fake->seen_rtv_resource == host_b && !fake->seen_rtv_desc_given && fake->seen_rtv_dest == kFakeCpuStart,
              "with no description (the resource's own format) the host is given none: descriptor 0, the second resource");

        // ---- the depth stencil view (slot 21) ----
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsv.Flags = D3D12_DSV_FLAG_READ_ONLY_DEPTH;
        vcall<void>(device, kDeviceCreateDsv, b, static_cast<const D3D12_DEPTH_STENCIL_VIEW_DESC*>(&dsv), std::uint64_t(dsv_cpu));
        check(fake->dsv_calls == 1 && fake->seen_dsv_resource == host_b, "CreateDepthStencilView (slot 21) got the host resource, not the title's proxy");
        check(fake->seen_dsv_dest == kFakeCpuStart && fake->seen_dsv_desc_given && fake->seen_dsv_format == DXGI_FORMAT_D32_FLOAT &&
                  fake->seen_dsv_flags == D3D12_DSV_FLAG_READ_ONLY_DEPTH,
              "its destination is descriptor 0 of the fake heap and its description arrived (format and read-only flag)");

        // ---- the unordered access view (slot 19): a resource and, optionally, the resource that holds its counter ----
        std::printf("     entering slot 19 (CreateUnorderedAccessView): with a counter resource, then without\n");
        std::fflush(stdout);
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = DXGI_FORMAT_UNKNOWN;
        uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        uav.Buffer.NumElements = 64;
        uav.Buffer.StructureByteStride = 16;
        vcall<void>(device, kDeviceCreateUav, a, b, static_cast<const D3D12_UNORDERED_ACCESS_VIEW_DESC*>(&uav), std::uint64_t(res_cpu + 3 * std::uint64_t{res_stride}));
        check(fake->uav_calls == 1 && fake->seen_uav_resource == host_a && fake->seen_uav_counter == host_b,
              "CreateUnorderedAccessView (slot 19) got the host resource and the host counter resource, not the title's proxies");
        check(fake->seen_uav_dest == kFakeCpuStart + 3 * res_stride && fake->seen_uav_desc_given && fake->seen_uav_elements == 64,
              "its destination is descriptor 3 of the fake heap and its description arrived (64 elements)");
        vcall<void>(device, kDeviceCreateUav, b, static_cast<void*>(nullptr), static_cast<const D3D12_UNORDERED_ACCESS_VIEW_DESC*>(&uav),
                    std::uint64_t(res_cpu + std::uint64_t{res_stride}));
        check(fake->uav_calls == 2 && fake->seen_uav_resource == host_b && fake->seen_uav_counter == nullptr,
              "without a counter resource the host is given none (a null stays a null)");

        // ---- the sampler (slot 22) ----
        std::printf("     entering slot 22 (CreateSampler)\n");
        std::fflush(stdout);
        D3D12_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_ANISOTROPIC;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_MIRROR;
        sampler.MipLODBias = 0.5f;
        sampler.MaxAnisotropy = 16;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        sampler.MinLOD = 0.0f;
        sampler.MaxLOD = 12.0f;
        vcall<void>(device, kDeviceCreateSampler, static_cast<const D3D12_SAMPLER_DESC*>(&sampler), std::uint64_t(sampler_cpu + sampler_stride));
        check(fake->sampler_calls == 1 && fake->seen_sampler_dest == kFakeCpuStart + sampler_stride,
              "CreateSampler (slot 22) reached the fake, its destination descriptor 1 of the fake heap");
        check(fake->seen_sampler.Filter == D3D12_FILTER_ANISOTROPIC && fake->seen_sampler.AddressU == D3D12_TEXTURE_ADDRESS_MODE_WRAP &&
                  fake->seen_sampler.AddressV == D3D12_TEXTURE_ADDRESS_MODE_CLAMP && fake->seen_sampler.AddressW == D3D12_TEXTURE_ADDRESS_MODE_MIRROR &&
                  fake->seen_sampler.MaxAnisotropy == 16 && fake->seen_sampler.ComparisonFunc == D3D12_COMPARISON_FUNC_LESS_EQUAL,
              "its filter, three address modes, anisotropy and comparison function arrived");
        check(fake->seen_sampler.MipLODBias == 0.5f && fake->seen_sampler.MinLOD == 0.0f && fake->seen_sampler.MaxLOD == 12.0f,
              "its three floats arrived (they sit inside the description the title wrote, not in registers)");

        // ---- CopyDescriptors (slot 23): two destination ranges, one source range, then sizes left out ----
        std::printf("     entering slots 23 (CopyDescriptors) and 24 (CopyDescriptorsSimple)\n");
        std::fflush(stdout);
        const D3D12_CPU_DESCRIPTOR_HANDLE dest_starts[2] = {{static_cast<SIZE_T>(res_cpu)}, {static_cast<SIZE_T>(res_cpu + 4 * std::uint64_t{res_stride})}};
        const UINT dest_sizes[2] = {2, 1};
        const D3D12_CPU_DESCRIPTOR_HANDLE src_starts[1] = {{static_cast<SIZE_T>(res_cpu + 6 * std::uint64_t{res_stride})}};
        const UINT src_sizes[1] = {3};
        vcall<void>(device, kDeviceCopyDescriptors, UINT(2), static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(dest_starts),
                    static_cast<const UINT*>(dest_sizes), UINT(1), static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(src_starts),
                    static_cast<const UINT*>(src_sizes), UINT(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
        check(fake->copy_calls == 1 && fake->seen_copy_dest_ranges == 2 && fake->seen_copy_src_ranges == 1 &&
                  fake->seen_copy_type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
              "CopyDescriptors (slot 23) reached the fake with two destination ranges, one source range and the heap type (from the stack)");
        check(fake->seen_copy_dest[0] == kFakeCpuStart && fake->seen_copy_dest[1] == kFakeCpuStart + 4 * res_stride &&
                  fake->seen_copy_src[0] == kFakeCpuStart + 6 * res_stride,
              "its range starts are descriptors 0, 4 and 6 of the fake heap");
        check(!fake->seen_copy_dest_sizes_null && !fake->seen_copy_src_sizes_null && fake->seen_copy_dest_sizes[0] == 2 &&
                  fake->seen_copy_dest_sizes[1] == 1 && fake->seen_copy_src_sizes[0] == 3,
              "its range sizes (2, 1 and 3) arrived");
        vcall<void>(device, kDeviceCopyDescriptors, UINT(1), static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(dest_starts),
                    static_cast<const UINT*>(nullptr), UINT(1), static_cast<const D3D12_CPU_DESCRIPTOR_HANDLE*>(src_starts),
                    static_cast<const UINT*>(nullptr), UINT(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
        check(fake->copy_calls == 2 && fake->seen_copy_dest_sizes_null && fake->seen_copy_src_sizes_null,
              "with the size arrays left out (every range one descriptor) the host is given none (a null stays a null)");

        // ---- CopyDescriptorsSimple (slot 24): the handles are in registers, the heap type is the fourth word, on the stack ----
        vcall<void>(device, kDeviceCopyDescriptorsSimple, UINT(3), std::uint64_t(res_cpu + 2 * std::uint64_t{res_stride}),
                    std::uint64_t(res_cpu + 5 * std::uint64_t{res_stride}), UINT(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV));
        check(fake->copy_simple_calls == 1 && fake->seen_simple_count == 3 && fake->seen_simple_type == D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
              "CopyDescriptorsSimple (slot 24) reached the fake with three descriptors and the heap type");
        check(fake->seen_simple_dest == kFakeCpuStart + 2 * res_stride && fake->seen_simple_src == kFakeCpuStart + 5 * res_stride,
              "its destination and source are descriptors 2 and 5 of the fake heap");

        // ---- residency (slots 34 and 35): an array of the title's proxies ----
        std::printf("     entering slots 34 (MakeResident) and 35 (Evict)\n");
        std::fflush(stdout);
        void* objects[2] = {a, b};
        const HRESULT resident = vcall<HRESULT>(device, kDeviceMakeResident, UINT(2), static_cast<void* const*>(objects));
        check(SUCCEEDED(resident) && fake->make_resident_calls == 1 && fake->seen_resident_count == 2, "MakeResident (slot 34) reached the fake with two objects");
        check(fake->seen_resident[0] == static_cast<ID3D12Pageable*>(host_a) && fake->seen_resident[1] == static_cast<ID3D12Pageable*>(host_b),
              "the objects it was given are the host resources, in order, not the title's proxies");
        check(fake->seen_resident_array != static_cast<const void*>(objects) && objects[0] == a && objects[1] == b,
              "the host was given a copy of the array; the title's own still holds its proxies");
        const HRESULT evicted = vcall<HRESULT>(device, kDeviceEvict, UINT(2), static_cast<void* const*>(objects));
        check(SUCCEEDED(evicted) && fake->evict_calls == 1 && fake->seen_evict_count == 2 &&
                  fake->seen_evicted[0] == static_cast<ID3D12Pageable*>(host_a) && fake->seen_evicted[1] == static_cast<ID3D12Pageable*>(host_b),
              "Evict (slot 35) reached the fake with the same two host resources");
    }
    if (a) vcall<ULONG>(a, kRelease);
    if (b) vcall<ULONG>(b, kRelease);
    if (rtv_heap) vcall<ULONG>(rtv_heap, kRelease);
    if (dsv_heap) vcall<ULONG>(dsv_heap, kRelease);
    if (res_heap) vcall<ULONG>(res_heap, kRelease);
    if (sampler_heap) vcall<ULONG>(sampler_heap, kRelease);
    std::printf("---- views, samplers, descriptor copies and residency done ----\n");
    std::fflush(stdout);
}

// The queries a title records for its GPU timing and its occlusion tests, the predicated draws, the multisample resolve, the discard and the
// bundle, entered through the console slots of the PC methods: BeginQuery (PC 52), EndQuery (53), ResolveQueryData (54), SetPredication (55),
// DiscardResource (51), ResolveSubresource (19) and ExecuteBundle (27), after CreateQueryHeap (device slot 39); and GetCopyableFootprints (device
// slot 38), a call of eight arguments whose last four travel on the stack and whose answers come back through the title's own arrays. The query
// heap, the buffers and the bundle are objects the title holds as proxies: the host list has to be given the host objects.
void run_list_queries(void* device, FakeDevice* fake, void* list, void* allocator) {
    constexpr unsigned kDeviceCreateCommandList = 12, kDeviceGetCopyableFootprints = 38, kDeviceCreateQueryHeap = 39;
    const unsigned s_begin = console_slot_of(52), s_end = console_slot_of(53), s_resolve = console_slot_of(54),
                   s_predication = console_slot_of(55), s_discard = console_slot_of(51), s_resolve_sub = console_slot_of(19),
                   s_bundle = console_slot_of(27);
    std::printf("---- queries, predication, discard, the resolve, the bundle and GetCopyableFootprints ----\n");
    std::printf("     console slots: BeginQuery %u, EndQuery %u, ResolveQueryData %u, SetPredication %u, DiscardResource %u, "
                "ResolveSubresource %u, ExecuteBundle %u\n",
                s_begin, s_end, s_resolve, s_predication, s_discard, s_resolve_sub, s_bundle);
    std::fflush(stdout);
    check(s_begin && s_end && s_resolve && s_predication && s_discard && s_resolve_sub && s_bundle,
          "the console list has a slot for each of these PC methods");
    FakeList* const real = fake->last_list;
    if (!real || !list) {
        check(false, "the list of the earlier phase is missing");
        return;
    }

    // ---- GetCopyableFootprints: the title's arrays are written by the host, the stack words reach it ----
    std::printf("     entering slot 38 (GetCopyableFootprints, eight arguments after the device)\n");
    std::fflush(stdout);
    D3D12_RESOURCE_DESC texture{};
    texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = 256;
    texture.Height = 128;
    texture.DepthOrArraySize = 1;
    texture.MipLevels = 3;
    texture.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texture.SampleDesc.Count = 1;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT layouts[2] = {};
    UINT rows[2] = {};
    UINT64 row_sizes[2] = {};
    UINT64 total = 0;
    vcall<void>(device, kDeviceGetCopyableFootprints, static_cast<const D3D12_RESOURCE_DESC*>(&texture), UINT(1), UINT(2), std::uint64_t(0x40),
                &layouts[0], &rows[0], &row_sizes[0], &total);
    check(fake->footprint_calls == 1 && fake->seen_fp_first == 1 && fake->seen_fp_count == 2 && fake->seen_fp_base == 0x40 &&
              fake->seen_fp_width == 256 && fake->seen_fp_mips == 3,
          "GetCopyableFootprints (slot 38) reached the fake with the title's description, first subresource 1, two subresources and base 0x40");
    check(layouts[0].Offset == 0x40 && layouts[0].Footprint.Width == 128 && layouts[0].Footprint.Height == 64 && layouts[0].Footprint.RowPitch == 256 &&
              layouts[0].Footprint.Format == DXGI_FORMAT_R8G8B8A8_UNORM && layouts[1].Offset == 0x1040 && layouts[1].Footprint.Width == 64 &&
              layouts[1].Footprint.Height == 32,
          "the layouts the host wrote came back through the title's own array (the fifth argument, from the stack)");
    check(rows[0] == 64 && rows[1] == 32 && row_sizes[0] == 512 && row_sizes[1] == 256 && total == 0x3040,
          "the row counts, the row sizes and the total came back through the sixth, seventh and eighth arguments");

    // ---- the query heaps and the buffer that takes the resolved data ----
    std::printf("     entering slot 39 (CreateQueryHeap): an occlusion heap and a timestamp heap\n");
    std::fflush(stdout);
    D3D12_QUERY_HEAP_DESC heap_desc{};
    heap_desc.Type = D3D12_QUERY_HEAP_TYPE_OCCLUSION;
    heap_desc.Count = 16;
    void* occlusion_heap = nullptr;
    HRESULT hr = vcall<HRESULT>(device, kDeviceCreateQueryHeap, &heap_desc, &__uuidof(ID3D12QueryHeap), &occlusion_heap);
    check(SUCCEEDED(hr) && occlusion_heap != nullptr, "CreateQueryHeap (slot 39) returns an object");
    check(fake->query_heap_calls == 1 && fake->seen_query_heap_type == D3D12_QUERY_HEAP_TYPE_OCCLUSION && fake->seen_query_heap_count == 16,
          "the fake saw the title's description");
    ID3D12QueryHeap* const host_occlusion = fake->last_query_heap ? static_cast<ID3D12QueryHeap*>(fake->last_query_heap) : nullptr;
    heap_desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    heap_desc.Count = 8;
    void* timestamp_heap = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreateQueryHeap, &heap_desc, &__uuidof(ID3D12QueryHeap), &timestamp_heap);
    ID3D12QueryHeap* const host_timestamp = fake->last_query_heap ? static_cast<ID3D12QueryHeap*>(fake->last_query_heap) : nullptr;
    check(SUCCEEDED(hr) && timestamp_heap != nullptr && host_timestamp && host_timestamp != host_occlusion, "a second heap, for timestamps, is made too");
    void* const a = make_resource(device);
    ID3D12Resource* const host_a = static_cast<ID3D12Resource*>(fake->last_resource);
    void* const b = make_resource(device);
    ID3D12Resource* const host_b = static_cast<ID3D12Resource*>(fake->last_resource);
    const bool ready = occlusion_heap && timestamp_heap && host_occlusion && host_timestamp && a && b && host_a && host_b && host_a != host_b;
    check(ready, "two query heaps and two resources are ready for the commands below");
    if (ready) {
        check(host_behind(occlusion_heap) == static_cast<void*>(host_occlusion) && host_behind(timestamp_heap) == static_cast<void*>(host_timestamp),
              "what the title holds for the heaps are the COM layer's proxies of the host heaps");

        std::printf("     entering the list's BeginQuery, EndQuery and ResolveQueryData\n");
        std::fflush(stdout);
        vcall<void>(list, s_begin, occlusion_heap, UINT(D3D12_QUERY_TYPE_OCCLUSION), UINT(3));
        check(real->begin_query_calls == 1 && real->seen_begin_heap == host_occlusion && real->seen_begin_type == D3D12_QUERY_TYPE_OCCLUSION &&
                  real->seen_begin_index == 3,
              "BeginQuery reached the fake list with the host heap, the type and the index");
        vcall<void>(list, s_end, occlusion_heap, UINT(D3D12_QUERY_TYPE_OCCLUSION), UINT(3));
        check(real->end_query_calls == 1 && real->seen_end_heap == host_occlusion && real->seen_end_type == D3D12_QUERY_TYPE_OCCLUSION &&
                  real->seen_end_index == 3,
              "EndQuery reached the fake list with the same");
        vcall<void>(list, s_end, timestamp_heap, UINT(D3D12_QUERY_TYPE_TIMESTAMP), UINT(5));
        check(real->end_query_calls == 2 && real->seen_end_heap == host_timestamp && real->seen_end_type == D3D12_QUERY_TYPE_TIMESTAMP &&
                  real->seen_end_index == 5,
              "a timestamp is written by EndQuery alone, with the timestamp heap");
        vcall<void>(list, s_resolve, timestamp_heap, UINT(D3D12_QUERY_TYPE_TIMESTAMP), UINT(2), UINT(4), a, std::uint64_t(0x40));
        check(real->resolve_query_calls == 1 && real->seen_resolve_heap == host_timestamp && real->seen_resolve_type == D3D12_QUERY_TYPE_TIMESTAMP,
              "ResolveQueryData reached the fake list with the host heap and the type");
        check(real->seen_resolve_start == 2 && real->seen_resolve_count == 4 && real->seen_resolve_dest == host_a && real->seen_resolve_offset == 0x40,
              "its first query, count, destination buffer (the host's) and offset arrived (the last three from the stack)");

        std::printf("     entering the list's SetPredication, DiscardResource and ResolveSubresource\n");
        std::fflush(stdout);
        vcall<void>(list, s_predication, a, std::uint64_t(0x20), UINT(D3D12_PREDICATION_OP_EQUAL_ZERO));
        check(real->predication_calls == 1 && real->seen_predication_buffer == host_a && real->seen_predication_offset == 0x20 &&
                  real->seen_predication_op == D3D12_PREDICATION_OP_EQUAL_ZERO,
              "SetPredication reached the fake list with the host buffer, the offset and the operation");
        vcall<void>(list, s_predication, static_cast<void*>(nullptr), std::uint64_t(0), UINT(D3D12_PREDICATION_OP_EQUAL_ZERO));
        check(real->predication_calls == 2 && real->seen_predication_buffer == nullptr, "a null buffer (predication off) stays null");
        D3D12_RECT discard_rect{0, 0, 64, 64};
        D3D12_DISCARD_REGION region{};
        region.NumRects = 1;
        region.pRects = &discard_rect;
        region.FirstSubresource = 0;
        region.NumSubresources = 1;
        vcall<void>(list, s_discard, a, static_cast<const D3D12_DISCARD_REGION*>(&region));
        check(real->discard_calls == 1 && real->seen_discard_resource == host_a && real->seen_discard_region_given && real->seen_discard_rects == 1,
              "DiscardResource reached the fake list with the host resource and the region");
        vcall<void>(list, s_discard, b, static_cast<const D3D12_DISCARD_REGION*>(nullptr));
        check(real->discard_calls == 2 && real->seen_discard_resource == host_b && !real->seen_discard_region_given,
              "with no region (the whole resource) the host is given none");
        vcall<void>(list, s_resolve_sub, a, UINT(0), b, UINT(1), UINT(DXGI_FORMAT_R8G8B8A8_UNORM));
        check(real->resolve_sub_calls == 1 && real->seen_resolve_sub_dst == host_a && real->seen_resolve_sub_src == host_b &&
                  real->seen_resolve_sub_dst_index == 0 && real->seen_resolve_sub_src_index == 1 &&
                  real->seen_resolve_sub_format == DXGI_FORMAT_R8G8B8A8_UNORM,
              "ResolveSubresource reached the fake list with the two host resources, their subresources and the format (from the stack)");

        // ---- a bundle: a second list the first one executes ----
        std::printf("     entering slot 12 (CreateCommandList, a bundle) and the list's ExecuteBundle\n");
        std::fflush(stdout);
        FakeList* const main_real = fake->last_list;
        void* bundle = nullptr;
        hr = vcall<HRESULT>(device, kDeviceCreateCommandList, std::uint64_t(0), std::uint64_t(D3D12_COMMAND_LIST_TYPE_BUNDLE),
                            reinterpret_cast<std::uint64_t>(allocator), std::uint64_t(0), &__uuidof(ID3D12GraphicsCommandList), &bundle);
        FakeList* const bundle_real = fake->last_list;
        fake->last_list = main_real;  // the later phases go on with the list of the frame
        check(SUCCEEDED(hr) && bundle != nullptr && bundle_real && bundle_real != main_real && rt::d3d12_xs::is_list_proxy(bundle),
              "CreateCommandList(BUNDLE) returns a list proxy over a second fake list");
        if (bundle && bundle_real) {
            vcall<void>(list, s_bundle, bundle);
            check(real->bundle_calls == 1 && real->seen_bundle == static_cast<ID3D12GraphicsCommandList*>(bundle_real),
                  "ExecuteBundle reached the fake list with the bundle's host list, not the title's proxy");
        }
        if (bundle) vcall<ULONG>(bundle, kRelease);
    }
    if (a) vcall<ULONG>(a, kRelease);
    if (b) vcall<ULONG>(b, kRelease);
    if (occlusion_heap) vcall<ULONG>(occlusion_heap, kRelease);
    if (timestamp_heap) vcall<ULONG>(timestamp_heap, kRelease);
    std::printf("---- queries, predication, discard, the resolve, the bundle and GetCopyableFootprints done ----\n");
    std::fflush(stdout);
}

// ID3D12Object::SetName (slot 6) on every kind of object a title names (a title gives a debug name to nearly everything it makes): a UTF-16
// string with a code point outside the first plane (two code units), passed through the COM layer's proxies (a resource, a root signature), the
// hand-built ones (the device, a queue, a fence, an allocator, a descriptor heap) and the list's. The host object must be handed the string whole.
void run_names(void* device, FakeDevice* fake, void* queue, void* fence, void* allocator, void* list, void* root) {
    constexpr unsigned kSetName = 6, kDeviceCreateDescriptorHeap = 14;
    std::printf("---- SetName on the objects a title names ----\n");
    std::fflush(stdout);
    const char16_t text[] = u"Frame 0 / GBuffer \u00e9\u4e16 \U0001F600";
    const std::u16string expected(text);
    const auto named = [&](void* object, const NameSpy& spy, const char* what) {
        const HRESULT hr = vcall<HRESULT>(object, kSetName, static_cast<const char16_t*>(text));
        check(SUCCEEDED(hr) && spy.calls == 1 && spy.name == expected, what);
    };
    std::printf("     entering SetName on the device, queue, fence, allocator, list, root signature, descriptor heap and a resource\n");
    std::fflush(stdout);
    named(device, fake->names, "SetName (slot 6) on the device proxy reached the host device with the whole string (UTF-16, a surrogate pair in it)");
    if (queue && fake->last_queue) named(queue, fake->last_queue->names, "SetName on the queue proxy reached the host queue with the whole string");
    if (fence && fake->last_fence) named(fence, fake->last_fence->names, "SetName on the fence proxy reached the host fence with the whole string");
    if (allocator && fake->last_allocator)
        named(allocator, fake->last_allocator->names, "SetName on the allocator proxy reached the host allocator with the whole string");
    if (list && fake->last_list) named(list, fake->last_list->names, "SetName on the list proxy reached the host list with the whole string");
    if (root && fake->last_root) named(root, fake->last_root->names, "SetName on a COM-layer proxy (a root signature) reached the host object with the whole string");

    D3D12_DESCRIPTOR_HEAP_DESC desc{};
    desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    desc.NumDescriptors = 2;
    void* heap = nullptr;
    const HRESULT hhr = vcall<HRESULT>(device, kDeviceCreateDescriptorHeap, &desc, &__uuidof(ID3D12DescriptorHeap), &heap);
    check(SUCCEEDED(hhr) && heap != nullptr && fake->last_heap != nullptr, "a descriptor heap to be named is made through slot 14");
    if (heap && fake->last_heap) named(heap, fake->last_heap->names, "SetName on the descriptor heap proxy reached the host heap with the whole string");
    if (heap) vcall<ULONG>(heap, kRelease);

    void* resource = make_resource(device);
    check(resource != nullptr && fake->last_resource != nullptr, "a resource to be named is made through slot 27");
    if (resource && fake->last_resource)
        named(resource, fake->last_resource->names, "SetName on a COM-layer proxy (a resource) reached the host resource with the whole string");
    if (resource) vcall<ULONG>(resource, kRelease);
    std::printf("---- SetName done ----\n");
    std::fflush(stdout);
}

// The compute side of the root bindings and the rest of the list's PC chain that no phase had entered: SetComputeRootSignature (PC slot 29),
// SetComputeRootDescriptorTable (31), SetComputeRoot32BitConstant (33) and SetComputeRoot32BitConstants (35) in their console slots, ClearState (11),
// CopyTiles (18: two resources, two structs and three words on the stack) and EndEvent (console slot 60: the console's chain has no SetMarker
// or BeginEvent). The graphics twins of the first four were entered before; these are the slots the Dispatch of a frame is set up with.
void run_list_compute(void* device, FakeDevice* fake, void* list, void* root, void* pso) {
    const unsigned s_compute_root = console_slot_of(29), s_compute_table = console_slot_of(31), s_compute_constant = console_slot_of(33),
                   s_compute_constants = console_slot_of(35), s_clear_state = console_slot_of(11), s_copy_tiles = console_slot_of(18),
                   s_end_event = console_slot_of(58);
    std::printf("---- the compute side of the root bindings, ClearState, CopyTiles and EndEvent ----\n");
    std::printf("     console slots: SetComputeRootSignature %u, table %u, constant %u and constants %u, ClearState %u, CopyTiles %u, EndEvent %u\n",
                s_compute_root, s_compute_table, s_compute_constant, s_compute_constants, s_clear_state, s_copy_tiles, s_end_event);
    std::fflush(stdout);
    check(s_compute_root == 33 && s_compute_table == 35 && s_compute_constant == 37 && s_compute_constants == 39 && s_clear_state == 11 &&
              s_copy_tiles == 18 && s_end_event == 60,
          "the console slots of these PC methods are 33, 35, 37, 39, 11, 18 and 60");
    FakeList* const real = fake->last_list;
    if (!real || !list || !root) {
        check(false, "the objects of the earlier phases are missing");
        return;
    }

    std::printf("     entering the list's SetComputeRootSignature, SetComputeRootDescriptorTable and the two root constant setters\n");
    std::fflush(stdout);
    vcall<void>(list, s_compute_root, reinterpret_cast<std::uint64_t>(root));
    check(real->compute_root != nullptr && real->compute_root == static_cast<ID3D12RootSignature*>(fake->last_root),
          "SetComputeRootSignature (console slot 33) got the host root signature, not the title's proxy");
    vcall<void>(list, s_compute_table, UINT(2), std::uint64_t(kFakeGpuStart + 2 * kFakeDescriptorSize));
    check(real->compute_table_calls == 1 && real->seen_compute_table_index == 2,
          "SetComputeRootDescriptorTable (console slot 35) reached the fake list with root parameter 2");
    info(real->seen_compute_table_base == kFakeGpuStart + 2 * kFakeDescriptorSize,
         "the GPU handle the host list got is the one the title passed (the fake heap's start plus two descriptors)");
    vcall<void>(list, s_compute_constant, UINT(5), UINT(0xCAFEF00Du), UINT(1));
    check(real->compute_constant_calls == 1 && real->seen_compute_constant_index == 5 && real->seen_compute_constant_value == 0xCAFEF00Du &&
              real->seen_compute_constant_offset == 1,
          "SetComputeRoot32BitConstant(5, 0xCAFEF00D, 1) reached the fake list");
    const UINT words[3] = {0xA1A1A1A1u, 0xB2B2B2B2u, 0xC3C3C3C3u};
    vcall<void>(list, s_compute_constants, UINT(6), UINT(3), static_cast<const void*>(words), UINT(0));
    check(real->compute_constants_calls == 1 && real->seen_compute_constants_index == 6 && real->seen_compute_constants_count == 3 &&
              real->seen_compute_constants_offset == 0,
          "SetComputeRoot32BitConstants(6, 3, ..., 0) reached the fake list with its index, count and offset");
    check(real->seen_compute_constants[0] == 0xA1A1A1A1u && real->seen_compute_constants[1] == 0xB2B2B2B2u &&
              real->seen_compute_constants[2] == 0xC3C3C3C3u,
          "and the three words behind its pointer");

    std::printf("     entering the list's ClearState, CopyTiles and EndEvent\n");
    std::fflush(stdout);
    vcall<void>(list, s_clear_state, reinterpret_cast<std::uint64_t>(pso));
    check(real->clear_state_calls == 1 && (pso == nullptr || (real->seen_clear_state_pso != nullptr &&
                                                              real->seen_clear_state_pso != reinterpret_cast<ID3D12PipelineState*>(pso))),
          "ClearState (slot 11) got the host pipeline state, not the title's proxy");
    vcall<void>(list, s_clear_state, std::uint64_t(0));
    check(real->clear_state_calls == 2 && real->seen_clear_state_pso == nullptr, "ClearState(null) stays null");

    void* const a = make_resource(device);
    FakeResource* const host_a = fake->last_resource;
    void* const b = make_resource(device);
    FakeResource* const host_b = fake->last_resource;
    check(a != nullptr && b != nullptr && host_a != nullptr && host_b != nullptr && host_a != host_b, "two resources for CopyTiles are made through slot 27");
    if (a && b && host_a && host_b) {
        const D3D12_TILED_RESOURCE_COORDINATE start{1, 2, 3, 4};
        D3D12_TILE_REGION_SIZE size{};
        size.NumTiles = 5;
        size.UseBox = FALSE;
        vcall<void>(list, s_copy_tiles, a, static_cast<const D3D12_TILED_RESOURCE_COORDINATE*>(&start),
                    static_cast<const D3D12_TILE_REGION_SIZE*>(&size), b, UINT64(0x20000),
                    UINT(D3D12_TILE_COPY_FLAG_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE));
        check(real->copy_tiles_calls == 1 && real->seen_tiles_resource == static_cast<ID3D12Resource*>(host_a) &&
                  real->seen_tiles_buffer == static_cast<ID3D12Resource*>(host_b),
              "CopyTiles (slot 18) got the two host resources, not the title's proxies");
        check(real->seen_tiles_start.X == 1 && real->seen_tiles_start.Y == 2 && real->seen_tiles_start.Z == 3 &&
                  real->seen_tiles_start.Subresource == 4 && real->seen_tiles_size.NumTiles == 5 && !real->seen_tiles_size.UseBox,
              "its start coordinate and region size came through");
        check(real->seen_tiles_offset == 0x20000 && real->seen_tiles_flags == UINT(D3D12_TILE_COPY_FLAG_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE),
              "its buffer offset and flags (the last two words, on the stack) came through");
    }
    if (a) vcall<ULONG>(a, kRelease);
    if (b) vcall<ULONG>(b, kRelease);
    vcall<void>(list, s_end_event);
    check(real->end_event_calls == 1, "EndEvent (console slot 60) reached the fake list");
    std::printf("---- the compute side of the root bindings, ClearState, CopyTiles and EndEvent done ----\n");
    std::fflush(stdout);
}

// The calls a title makes about the device and the queue besides the frame itself, entered as guest code: CheckFeatureSupport (device slot 13, where
// the console answers the formats desktop DXGI has no number for), the two struct returns GetResourceAllocationInfo (slot 25, sixteen bytes) and
// GetCustomHeapProperties (slot 26, twenty bytes) in the order the retail title calls them (the result buffer in RCX, the device in RDX) and in the
// PC order, the queue's Wait (slot 15), its debug markers (11 to 13), the timestamp frequency the retail title reads every frame (slot 18, called
// with one pointer to eight bytes) and ExecuteCommandLists with two lists, and the resource's own Map, Unmap, WriteToSubresource,
// ReadFromSubresource and GetHeapProperties. None of them had been entered below the title before.
void run_device_info(void* device, FakeDevice* fake, void* queue, void* fence, void* allocator, void* list) {
    constexpr unsigned kDeviceCreateCommandList = 12, kDeviceCheckFeatureSupport = 13, kDeviceGetResourceAllocationInfo = 25,
                       kDeviceGetCustomHeapProperties = 26;
    constexpr unsigned kQueueExecuteCommandLists = 10, kQueueSetMarker = 11, kQueueBeginEvent = 12, kQueueEndEvent = 13, kQueueWait = 15,
                       kQueueFrequency = 18;
    std::printf("---- the device's questions, the queue's other calls and the resource's own methods ----\n");
    std::fflush(stdout);

    // ---- CheckFeatureSupport (slot 13): (feature, data, size) ----
    {
        std::printf("     entering device slot 13 (CheckFeatureSupport)\n");
        std::fflush(stdout);
        D3D12_FEATURE_DATA_D3D12_OPTIONS options{};
        HRESULT hr = vcall<HRESULT>(device, kDeviceCheckFeatureSupport, UINT(D3D12_FEATURE_D3D12_OPTIONS), &options, UINT(sizeof options));
        check(SUCCEEDED(hr) && fake->feature_calls == 1 && fake->seen_feature == D3D12_FEATURE_D3D12_OPTIONS &&
                  fake->seen_feature_size == sizeof options,
              "CheckFeatureSupport (slot 13) reached the fake with the feature and the size");
        check(options.ResourceBindingTier == D3D12_RESOURCE_BINDING_TIER_3, "what the fake wrote came back through the title's own structure");
        check(!fake->seen_feature_console && !rt::d3d12_xs::console_feature_query(), "a host caller's query is not marked as a console one");

        // The console's depth formats (118 to 120) have no slot on desktop DXGI: the title is told two planes without the host device being asked.
        // A host caller is not the title: the host device answers.
        D3D12_FEATURE_DATA_FORMAT_INFO host_asked{static_cast<DXGI_FORMAT>(118), 0};
        hr = vcall<HRESULT>(device, kDeviceCheckFeatureSupport, UINT(D3D12_FEATURE_FORMAT_INFO), &host_asked, UINT(sizeof host_asked));
        check(SUCCEEDED(hr) && fake->feature_calls == 2 && host_asked.PlaneCount == 1,
              "format 118 asked by a host caller goes to the host device (one plane)");

        rt::d3d12_xs::set_console_caller([](std::uint64_t) { return true; });
        for (const unsigned format : {118u, 119u, 120u}) {
            D3D12_FEATURE_DATA_FORMAT_INFO info{static_cast<DXGI_FORMAT>(format), 0};
            const unsigned before = fake->feature_calls;
            hr = vcall<HRESULT>(device, kDeviceCheckFeatureSupport, UINT(D3D12_FEATURE_FORMAT_INFO), &info, UINT(sizeof info));
            check(SUCCEEDED(hr) && info.PlaneCount == 2 && fake->feature_calls == before,
                  "a console depth format (118 to 120) asked by the title is answered with two planes, the host device is not asked");
        }
        D3D12_FEATURE_DATA_FORMAT_INFO plain{DXGI_FORMAT_R8G8B8A8_UNORM, 0};
        hr = vcall<HRESULT>(device, kDeviceCheckFeatureSupport, UINT(D3D12_FEATURE_FORMAT_INFO), &plain, UINT(sizeof plain));
        check(SUCCEEDED(hr) && plain.PlaneCount == 1 && fake->feature_calls == 3 && fake->seen_feature_console,
              "another format asked by the title goes to the host device, which sees the query marked as the console's");
        check(!rt::d3d12_xs::console_feature_query(), "the mark is gone again once the call has returned");
        D3D12_FEATURE_DATA_FORMAT_INFO wrong_size{static_cast<DXGI_FORMAT>(118), 0};
        hr = vcall<HRESULT>(device, kDeviceCheckFeatureSupport, UINT(D3D12_FEATURE_FORMAT_INFO), &wrong_size, UINT(4));
        check(SUCCEEDED(hr) && fake->feature_calls == 4 && fake->seen_feature_size == 4 && wrong_size.PlaneCount == 0,
              "a size that is not the structure's is not answered by the proxy: the host device gets it as it is");
        rt::d3d12_xs::set_console_caller(nullptr);
    }

    // ---- GetResourceAllocationInfo (slot 25): (mask, count, descriptions) and sixteen bytes back ----
    {
        std::printf("     entering device slots 25 (GetResourceAllocationInfo) and 26 (GetCustomHeapProperties)\n");
        std::fflush(stdout);
        void** const table = *reinterpret_cast<void***>(device);
        D3D12_RESOURCE_DESC descs[2] = {};
        for (auto& d : descs) {
            d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
            d.Height = 1;
            d.DepthOrArraySize = 1;
            d.MipLevels = 1;
            d.SampleDesc.Count = 1;
            d.Flags = static_cast<D3D12_RESOURCE_FLAGS>(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | 0x00400000u);  // and a bit only the console has
        }
        descs[0].Width = 100000;
        descs[0].Layout = static_cast<D3D12_TEXTURE_LAYOUT>(0x101);  // the console's tiled word, which a buffer cannot have on the PC
        descs[1].Width = 4096;
        descs[1].Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        const D3D12_RESOURCE_FLAGS console_flags = descs[0].Flags;

        D3D12_RESOURCE_ALLOCATION_INFO got{7, 7};
        void* const answered = gta6rt::guest::call<void*, void*, void*, UINT, UINT, const D3D12_RESOURCE_DESC*>(
            reinterpret_cast<gta6rt_gva>(table[kDeviceGetResourceAllocationInfo]), &got, device, UINT(1), UINT(2), descs);
        check(answered == &got, "GetResourceAllocationInfo (slot 25) called with the result buffer first (the console's order) answers the buffer");
        check(got.SizeInBytes == 0x30000 && got.Alignment == 0x10000, "and wrote the host device's answer into it (two buffers: 128 KiB and 64 KiB)");
        check(fake->alloc_calls == 1 && fake->seen_alloc_mask == 1 && fake->seen_alloc_count == 2, "the host device got the mask and the count");
        check(fake->seen_alloc_descs != nullptr && fake->seen_alloc_descs != descs, "it got a copy of the descriptions, not the title's array");
        check(fake->seen_alloc_first.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR && fake->seen_alloc_second.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
              "the console's layout word of a buffer is a row-major layout on the PC; a row-major one stays");
        check(fake->seen_alloc_first.Flags == D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS &&
                  fake->seen_alloc_second.Flags == D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
              "the flag bits only the console has were taken off, the PC ones kept");
        check(fake->seen_alloc_first.Width == 100000 && fake->seen_alloc_second.Width == 4096, "the widths came through");
        check(descs[0].Layout == static_cast<D3D12_TEXTURE_LAYOUT>(0x101) && descs[0].Flags == console_flags && descs[1].Flags == console_flags,
              "the title's own descriptions were not written");

        // The same call in the PC order (a caller that is not the title): the device first, the buffer second. Layout and flags go on as they are.
        D3D12_RESOURCE_ALLOCATION_INFO got_pc{7, 7};
        void* const answered_pc = vcall<void*>(device, kDeviceGetResourceAllocationInfo, &got_pc, UINT(0), UINT(1), static_cast<const D3D12_RESOURCE_DESC*>(&descs[1]));
        check(answered_pc == &got_pc && got_pc.SizeInBytes == 0x10000 && got_pc.Alignment == 0x10000,
              "GetResourceAllocationInfo (slot 25) in the PC order writes the buffer too (one 4096-byte buffer: 64 KiB)");
        check(fake->alloc_calls == 2 && fake->seen_alloc_mask == 0 && fake->seen_alloc_count == 1, "its mask and count arrived");
        check(fake->seen_alloc_first.Flags == console_flags && fake->seen_alloc_first.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR,
              "the description reached the host device as the caller wrote it (a PC-order caller is not cleaned)");

        // ---- GetCustomHeapProperties (slot 26): (node mask, heap type), twenty bytes back ----
        D3D12_HEAP_PROPERTIES props{};
        props.Type = D3D12_HEAP_TYPE_READBACK;  // not what the host writes: the call has to overwrite it
        void* const answered_heap = gta6rt::guest::call<void*, void*, void*, UINT, UINT>(
            reinterpret_cast<gta6rt_gva>(table[kDeviceGetCustomHeapProperties]), &props, device, UINT(1), UINT(D3D12_HEAP_TYPE_UPLOAD));
        check(answered_heap == &props, "GetCustomHeapProperties (slot 26) called with the result buffer first (the console's order) answers the buffer");
        check(props.Type == D3D12_HEAP_TYPE_CUSTOM && props.CPUPageProperty == D3D12_CPU_PAGE_PROPERTY_WRITE_COMBINE &&
                  props.MemoryPoolPreference == D3D12_MEMORY_POOL_L0 && props.CreationNodeMask == 1,
              "and wrote the host device's answer into it");
        check(fake->heap_props_calls == 1 && fake->seen_heap_props_node == 1 && fake->seen_heap_props_type == D3D12_HEAP_TYPE_UPLOAD,
              "the node mask and the heap type reached the host device");
        D3D12_HEAP_PROPERTIES props_pc{};
        void* const answered_heap_pc = vcall<void*>(device, kDeviceGetCustomHeapProperties, &props_pc, UINT(1), UINT(D3D12_HEAP_TYPE_DEFAULT));
        check(answered_heap_pc == &props_pc && props_pc.Type == D3D12_HEAP_TYPE_CUSTOM && props_pc.MemoryPoolPreference == D3D12_MEMORY_POOL_L1 &&
                  fake->heap_props_calls == 2 && fake->seen_heap_props_type == D3D12_HEAP_TYPE_DEFAULT,
              "GetCustomHeapProperties (slot 26) in the PC order (the device first) writes the buffer too");
    }

    // ---- the queue: Wait (15), the markers (11 to 13), the frequency the title reads (18) and a submission of two lists ----
    FakeQueue* const q = fake->last_queue;
    if (queue && fence && q) {
        std::printf("     entering queue slots 15 (Wait), 11 to 13 (markers), 18 (frequency) and 10 (two lists)\n");
        std::fflush(stdout);
        IUnknown* const host_fence = rt::d3d12_xs::real_object_behind_proxy(fence);
        const HRESULT whr = vcall<HRESULT>(queue, kQueueWait, reinterpret_cast<std::uint64_t>(fence), std::uint64_t(33));
        check(SUCCEEDED(whr) && q->waits == 1 && q->waited_value == 33, "Wait(fence, 33) (queue slot 15) reached the fake queue");
        check(host_fence != nullptr && static_cast<IUnknown*>(q->waited_fence) == host_fence, "it saw the host fence, not the proxy");

        const char text[8] = "frame";
        vcall<void>(queue, kQueueSetMarker, UINT(2), static_cast<const void*>(text), UINT(sizeof text));
        check(q->markers == 1 && q->seen_marker_metadata == 2 && q->seen_marker_data == text && q->seen_marker_size == sizeof text,
              "SetMarker (queue slot 11) reached the fake queue with its metadata, data pointer and size");
        vcall<void>(queue, kQueueBeginEvent, UINT(3), static_cast<const void*>(text), UINT(sizeof text));
        vcall<void>(queue, kQueueEndEvent);
        check(q->begin_events == 1 && q->seen_event_metadata == 3 && q->end_events == 1, "BeginEvent and EndEvent (queue slots 12 and 13) reached the fake queue");

        // The retail title reads slot 18 every frame with one pointer to eight bytes (a frequency); the PC's slot 18 is GetDesc, which writes
        // sixteen. Behind the eight bytes the canary must stay.
        struct Frequency {
            std::uint64_t value;
            std::uint64_t canary;
        } frequency{0, 0x5a5a5a5a5a5a5a5aull};
        rt::d3d12_xs::set_console_caller([](std::uint64_t) { return true; });
        const HRESULT fhr = vcall<HRESULT>(queue, kQueueFrequency, &frequency);
        rt::d3d12_xs::set_console_caller(nullptr);
        check(SUCCEEDED(fhr) && frequency.value == 25000000, "queue slot 18 called by the title is the timestamp frequency: eight bytes, 25 MHz");
        check(frequency.canary == 0x5a5a5a5a5a5a5a5aull, "and nothing behind them (the PC's GetDesc would have written sixteen)");
        D3D12_COMMAND_QUEUE_DESC qdesc{};
        qdesc.Priority = -1;
        vcall<void>(queue, kQueueFrequency, &qdesc);  // a host caller: the PC's slot 18
        check(qdesc.Type == D3D12_COMMAND_LIST_TYPE_COMPUTE && qdesc.Priority == 100 && qdesc.NodeMask == 1,
              "queue slot 18 called by a host caller is the PC's GetDesc: the description is written through the pointer");

        // Two lists in one submission: the array is unwrapped as a whole, in order, and the title's own array is left alone.
        void* second_list = nullptr;
        FakeList* const main_real_list = fake->last_list;  // the phases after this one take the list of the frame as the fake's last
        const HRESULT lhr = vcall<HRESULT>(device, kDeviceCreateCommandList, std::uint64_t(0), std::uint64_t(D3D12_COMMAND_LIST_TYPE_DIRECT),
                                           reinterpret_cast<std::uint64_t>(allocator), std::uint64_t(0), &__uuidof(ID3D12GraphicsCommandList),
                                           &second_list);
        check(SUCCEEDED(lhr) && second_list != nullptr && list != nullptr, "a second command list is made through slot 12");
        if (second_list && list) {
            ID3D12CommandList* const host_first = rt::d3d12_xs::list_proxy_real_list(list);
            ID3D12CommandList* const host_second = rt::d3d12_xs::list_proxy_real_list(second_list);
            void* lists[2] = {second_list, list};
            const unsigned before = q->executes;
            vcall<void>(queue, kQueueExecuteCommandLists, UINT(2), static_cast<void* const*>(lists));
            check(q->executes == before + 1 && q->executed_count == 2, "ExecuteCommandLists with two lists reached the fake queue once, with a count of two");
            check(host_first != nullptr && host_second != nullptr && q->executed_lists[0] == host_second && q->executed_lists[1] == host_first,
                  "it saw the two host lists, in the title's order");
            check(lists[0] == second_list && lists[1] == list, "the title's own array was not written");
            vcall<ULONG>(second_list, kRelease);
        }
        fake->last_list = main_real_list;
    }

    // ---- the resource's own methods: Map 8, Unmap 9, WriteToSubresource 12, ReadFromSubresource 13, GetHeapProperties 14 ----
    void* resource = make_resource(device);
    check(resource != nullptr && fake->last_resource != nullptr, "a resource for its own methods is made through slot 27");
    if (resource && fake->last_resource) {
        constexpr unsigned kResourceMap = 8, kResourceUnmap = 9, kResourceWrite = 12, kResourceRead = 13, kResourceGetHeapProperties = 14;
        FakeResource* const host = fake->last_resource;
        std::printf("     entering resource slots 8 (Map), 9 (Unmap), 12, 13 (Write and ReadFromSubresource) and 14 (GetHeapProperties)\n");
        std::fflush(stdout);
        const D3D12_RANGE read_range{16, 64};
        void* mapped = nullptr;
        const HRESULT mhr = vcall<HRESULT>(resource, kResourceMap, UINT(3), static_cast<const D3D12_RANGE*>(&read_range), &mapped);
        check(SUCCEEDED(mhr) && host->maps == 1 && host->seen_map_sub == 3 && host->seen_map_range_given && host->seen_map_range_begin == 16 &&
                  host->seen_map_range_end == 64,
              "Map (slot 8) reached the host resource with its subresource and range");
        check(mapped != nullptr && mapped == host->backing, "the pointer the host mapped came back through the title's void**");
        vcall<void>(resource, kResourceUnmap, UINT(3), static_cast<const D3D12_RANGE*>(nullptr));
        check(host->unmaps == 1 && host->seen_unmap_sub == 3 && !host->seen_unmap_range_given, "Unmap (slot 9) reached the host resource, a null range stays null");
        const D3D12_RANGE written{0, 8};
        vcall<void>(resource, kResourceUnmap, UINT(0), static_cast<const D3D12_RANGE*>(&written));
        check(host->unmaps == 2 && host->seen_unmap_range_given && host->seen_unmap_range_end == 8, "Unmap with a written range passes the range on");

        // The last two of WriteToSubresource's five arguments travel on the stack.
        const D3D12_BOX box{1, 2, 3, 4, 5, 6};
        unsigned char pixels[16] = {};
        const HRESULT whr2 = vcall<HRESULT>(resource, kResourceWrite, UINT(2), static_cast<const D3D12_BOX*>(&box), static_cast<const void*>(pixels),
                                            UINT(256), UINT(4096));
        check(SUCCEEDED(whr2) && host->writes == 1 && host->seen_write_sub == 2 && host->seen_write_box_given && host->seen_write_box.left == 1 &&
                  host->seen_write_box.back == 6 && host->seen_write_src == pixels,
              "WriteToSubresource (slot 12) reached the host resource with its subresource, box and source");
        check(host->seen_write_row == 256 && host->seen_write_depth == 4096, "its row and depth pitches (on the stack) arrived");
        const HRESULT rhr = vcall<HRESULT>(resource, kResourceRead, static_cast<void*>(pixels), UINT(128), UINT(2048), UINT(1),
                                           static_cast<const D3D12_BOX*>(nullptr));
        check(SUCCEEDED(rhr) && host->reads == 1 && host->seen_read_dst == pixels && host->seen_read_row == 128 && host->seen_read_depth == 2048 &&
                  host->seen_read_sub == 1 && !host->seen_read_box_given,
              "ReadFromSubresource (slot 13) reached the host resource: destination, pitches, subresource, and the box (null on the stack) as given");
        D3D12_HEAP_PROPERTIES props{};
        D3D12_HEAP_FLAGS flags = D3D12_HEAP_FLAG_NONE;
        const HRESULT ghr = vcall<HRESULT>(resource, kResourceGetHeapProperties, &props, &flags);
        check(SUCCEEDED(ghr) && props.Type == D3D12_HEAP_TYPE_UPLOAD && props.CreationNodeMask == 1 && flags == D3D12_HEAP_FLAG_SHARED,
              "GetHeapProperties (slot 14) wrote both out pointers of the title");
        vcall<ULONG>(resource, kRelease);
    }
    std::printf("---- the device's questions, the queue's other calls and the resource's own methods done ----\n");
    std::fflush(stdout);
}

// The newer layout of the queue, which the retail title is measured on (it reads slot 18 as the timestamp frequency every frame): two methods
// are inserted before Signal, so Signal is slot 16, Wait 17, the frequency 18, the calibration 19, GetDesc 20, SignalX 25 and PresentX 32. The
// layout is found out from the first fence that reaches slot 16 or 17, and the finding is kept in the device proxy for every queue, so this phase
// has a device of its own (the phases above ran on the older layout: Signal 14, PresentX 30).
void run_newer_queue_layout() {
    constexpr unsigned kDeviceCreateCommandQueue = 8;
    constexpr unsigned kSignalNewer = 16, kWaitNewer = 17, kFrequencyNewer = 18, kCalibrationNewer = 19, kGetDescNewer = 20, kSignalXNewer = 25,
                       kOlderSignal = 14, kNewerPresentX = 32;
    std::printf("---- the newer queue layout: Signal 16, Wait 17, frequency 18, SignalX 25, PresentX 32 ----\n");
    std::fflush(stdout);
    auto* fake = new FakeDevice;
    void* device = nullptr;
    HRESULT hr = rt::d3d12_xs::create_device_proxy(fake, __uuidof(ID3D12Device), &device, /*console_lists=*/true);
    check(SUCCEEDED(hr) && device != nullptr, "a second device proxy is made over a second fake, for the newer layout");
    if (!device) {
        delete fake;
        return;
    }
    void* queue = nullptr;
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    hr = vcall<HRESULT>(device, kDeviceCreateCommandQueue, &desc, &__uuidof(ID3D12CommandQueue), &queue);
    check(SUCCEEDED(hr) && queue != nullptr, "a queue on the second device");
    void* fence = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreateFence, std::uint64_t(0), std::uint32_t(0), &__uuidof(ID3D12Fence), &fence);
    check(SUCCEEDED(hr) && fence != nullptr, "a fence on the second device");
    void* root = nullptr;
    const unsigned char blob[8] = {'D', 'X', 'B', 'C', 0, 0, 0, 0};
    hr = vcall<HRESULT>(device, kDeviceCreateRootSignature, UINT(1), static_cast<const void*>(blob), SIZE_T(sizeof blob),
                        &__uuidof(ID3D12RootSignature), &root);
    check(SUCCEEDED(hr) && root != nullptr, "and a root signature (the proxy the plane of a present will hold)");
    FakeQueue* const q = fake->last_queue;
    if (queue && fence && root && q) {
        IUnknown* const host_fence = rt::d3d12_xs::real_object_behind_proxy(fence);
        check(host_fence != nullptr, "the fence proxy has a host fence behind it");

        // Nothing has told the layout yet. A fence at slot 16 is the newer layout's Signal: it is told by that, and the call reaches the host's Signal.
        std::printf("     entering queue slot 16 (the newer Signal)\n");
        std::fflush(stdout);
        hr = vcall<HRESULT>(queue, kSignalNewer, reinterpret_cast<std::uint64_t>(fence), std::uint64_t(41));
        check(SUCCEEDED(hr) && q->signals == 1 && q->signaled_value == 41 && static_cast<IUnknown*>(q->signaled_fence) == host_fence,
              "slot 16 with a fence is Signal(fence, 41) of the newer layout, and it reached the fake queue with the host fence");
        hr = vcall<HRESULT>(queue, kWaitNewer, reinterpret_cast<std::uint64_t>(fence), std::uint64_t(42));
        check(SUCCEEDED(hr) && q->waits == 1 && q->waited_value == 42 && static_cast<IUnknown*>(q->waited_fence) == host_fence,
              "slot 17 with a fence is Wait(fence, 42), and it reached the fake queue with the host fence");

        // The layout is known now: 18 to 20 are the PC's 16 to 18 (frequency, calibration, GetDesc).
        struct Frequency {
            std::uint64_t value;
            std::uint64_t canary;
        } frequency{0, 0x5a5a5a5a5a5a5a5aull};
        hr = vcall<HRESULT>(queue, kFrequencyNewer, &frequency);
        check(SUCCEEDED(hr) && frequency.value == 25000000 && frequency.canary == 0x5a5a5a5a5a5a5a5aull,
              "slot 18 is the timestamp frequency (25 MHz), eight bytes and nothing behind them");
        std::uint64_t gpu = 0, cpu = 0;
        hr = vcall<HRESULT>(queue, kCalibrationNewer, &gpu, &cpu);
        check(SUCCEEDED(hr) && gpu == 111 && cpu == 222, "slot 19 is GetClockCalibration: both timestamps came back");
        D3D12_COMMAND_QUEUE_DESC qdesc{};
        qdesc.Priority = -1;
        vcall<void>(queue, kGetDescNewer, &qdesc);
        check(qdesc.Type == D3D12_COMMAND_LIST_TYPE_COMPUTE && qdesc.Priority == 100 && qdesc.NodeMask == 1, "slot 20 is GetDesc: the description came back through the pointer");

        // SignalX (slot 25): the console's Signal with one more word; it is forwarded as Signal.
        hr = vcall<HRESULT>(queue, kSignalXNewer, reinterpret_cast<std::uint64_t>(fence), std::uint64_t(43), std::uint64_t(0));
        check(SUCCEEDED(hr) && q->signals == 2 && q->signaled_value == 43 && static_cast<IUnknown*>(q->signaled_fence) == host_fence,
              "slot 25 (SignalX) with a fence reached the fake queue as Signal(fence, 43)");

        // The two methods the newer layout inserts at 14 and 15 are console-only: with no fence in the first argument they answer S_OK and nothing
        // reaches the host queue. With a fence there they would be the older layout's Signal, which this queue is known not to have.
        const std::uint64_t not_a_fence[2] = {0, 0};  // readable memory that is no proxy: the proxy looks at the first word of what it is given
        hr = vcall<HRESULT>(queue, kOlderSignal, reinterpret_cast<std::uint64_t>(&not_a_fence), std::uint64_t(99));
        check(hr == S_OK && q->signals == 2 && q->waits == 1, "slot 14 with no fence is a console-only method of the newer layout: S_OK, nothing forwarded");

        // PresentX is slot 32 here, and slot 30 is not a present: the same checks as the older layout's, on this layout's slot.
        run_present(device, fake, queue, root, kNewerPresentX);
    }

    if (queue) vcall<ULONG>(queue, kRelease);
    if (fence) vcall<ULONG>(fence, kRelease);
    if (root) vcall<ULONG>(root, kRelease);
    const ULONG last = vcall<ULONG>(device, kRelease);
    check(last == 0, "the last Release of the second device proxy reaches zero");
    std::printf("---- the newer queue layout done ----\n");
    std::fflush(stdout);
}

// The resources the retail title makes: its render targets go through device slot 127 (the argument list of ID3D12Device10::
// CreateCommittedResource3, with the console's layout word in the description and Xbox bits above the PC resource flags), not through
// slot 27. The host device must be asked for the PC form of what the title asked for; the title's own memory must stay as it was; and what
// comes back is an object the title can call.
void run_title_resources(void* device, FakeDevice* fake) {
    constexpr unsigned kDeviceCreateCommittedResource3X = 127;
    constexpr std::uint32_t kXboxOnlyFlag = 0x00200000;  // a bit above the PC resource flags
    constexpr std::uint32_t kXboxTiledLayout = 0x101;    // the console's layout word for a tiled texture
    std::printf("---- the title's resources: committed resources through slot 127 ----\n");
    std::fflush(stdout);

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC1 desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = 3840;
    desc.Height = 2160;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Layout = static_cast<D3D12_TEXTURE_LAYOUT>(kXboxTiledLayout);
    desc.Flags = static_cast<D3D12_RESOURCE_FLAGS>(D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | kXboxOnlyFlag);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    clear.Color[3] = 1.0f;
    void* resource = nullptr;
    std::printf("     entering slot 127 (CreateCommittedResource3X, ten arguments after the device)\n");
    std::fflush(stdout);
    HRESULT hr = vcall<HRESULT>(device, kDeviceCreateCommittedResource3X, &heap, std::uint64_t(0), &desc, std::uint64_t(0xFFFFFFFFull), &clear,
                                std::uint64_t(0), std::uint64_t(0), std::uint64_t(0), &__uuidof(ID3D12Resource), &resource);
    check(SUCCEEDED(hr) && resource != nullptr, "CreateCommittedResource3X (slot 127) returns an object");
    check(fake->committed3_calls == 1, "it reached the host device's CreateCommittedResource3");
    check(fake->seen3_heap_type == D3D12_HEAP_TYPE_DEFAULT && fake->seen3_desc.Width == 3840 && fake->seen3_desc.Height == 2160 &&
              fake->seen3_desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM,
          "the host saw the heap and the shape the title asked for");
    check(fake->seen3_desc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN, "the console's layout word was replaced by the PC's UNKNOWN for a texture");
    check(fake->seen3_desc.Flags == D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, "the Xbox-only flag bit was dropped, the PC bit kept");
    check(fake->seen3_layout == 0xFFFFFFFFu, "the initial layout went on as the title passed it (UNDEFINED)");
    check(fake->seen3_clear_given && fake->seen3_clear.Format == DXGI_FORMAT_R8G8B8A8_UNORM && fake->seen3_clear.Color[3] == 1.0f,
          "the optimized clear value arrived");
    check(fake->seen3_castable_count == 0, "the castable format count arrived");
    check(static_cast<std::uint32_t>(desc.Layout) == kXboxTiledLayout &&
              static_cast<std::uint32_t>(desc.Flags) == (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | kXboxOnlyFlag),
          "the title's own description was not written");
    if (resource && fake->last_resource) {
        check(host_behind(resource) == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
              "what the title holds is the COM layer's proxy of the host resource");
        D3D12_RESOURCE_DESC got{};
        vcall<void>(resource, 10, &got);
        check(got.Width == 3840 && got.Height == 2160, "the proxy can be called: GetDesc (slot 10) answers the host resource's shape");
    }
    if (resource) vcall<ULONG>(resource, kRelease);

    // A buffer takes the row-major layout, not the texture's UNKNOWN.
    D3D12_RESOURCE_DESC1 buffer{};
    buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    buffer.Width = 65536;
    buffer.Height = 1;
    buffer.DepthOrArraySize = 1;
    buffer.MipLevels = 1;
    buffer.SampleDesc.Count = 1;
    buffer.Layout = static_cast<D3D12_TEXTURE_LAYOUT>(1);
    buffer.Flags = static_cast<D3D12_RESOURCE_FLAGS>(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | kXboxOnlyFlag);
    void* buffer_resource = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreateCommittedResource3X, &heap, std::uint64_t(0), &buffer, std::uint64_t(0xFFFFFFFFull),
                        static_cast<const D3D12_CLEAR_VALUE*>(nullptr), std::uint64_t(0), std::uint64_t(0), std::uint64_t(0),
                        &__uuidof(ID3D12Resource), &buffer_resource);
    check(SUCCEEDED(hr) && buffer_resource != nullptr && fake->committed3_calls == 2, "a buffer through slot 127 reaches the host too");
    check(fake->seen3_desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && fake->seen3_desc.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR &&
              fake->seen3_desc.Flags == D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS && fake->seen3_desc.Width == 65536,
          "the host saw a ROW_MAJOR buffer with the PC flag only");
    check(!fake->seen3_clear_given, "no clear value for a buffer: none is passed on");
    if (buffer_resource) vcall<ULONG>(buffer_resource, kRelease);

    // Without a description, or without a place for the answer, the call is refused and the host is not asked.
    void* none = reinterpret_cast<void*>(0x1);
    hr = vcall<HRESULT>(device, kDeviceCreateCommittedResource3X, &heap, std::uint64_t(0), static_cast<const D3D12_RESOURCE_DESC1*>(nullptr),
                        std::uint64_t(0xFFFFFFFFull), &clear, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0),
                        &__uuidof(ID3D12Resource), &none);
    check(FAILED(hr) && none == nullptr && fake->committed3_calls == 2, "a call without a description fails, clears the out pointer and never reaches the host");

    // Slot 133, CreatePlacedResourceX(va, desc, state, clear, riid, out): the title places a resource on memory it has mapped. No handler
    // for buffers on the title's own pages is registered here, so the host makes the stand-in: a committed resource of the PC shape.
    // The title must get an object it can call, with the console's words (layout, state 0xFFFFFFFF, the Xbox flag bit) turned into PC ones.
    constexpr unsigned kDeviceCreatePlacedResourceX = 133;
    constexpr std::uint64_t kFakePlacementVa = 0x2'0000'0000ull;
    D3D12_RESOURCE_DESC placed{};
    placed.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    placed.Width = 1920;
    placed.Height = 1080;
    placed.DepthOrArraySize = 1;
    placed.MipLevels = 1;
    placed.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    placed.SampleDesc.Count = 1;
    placed.Layout = static_cast<D3D12_TEXTURE_LAYOUT>(kXboxTiledLayout);
    placed.Flags = static_cast<D3D12_RESOURCE_FLAGS>(D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | kXboxOnlyFlag);
    void* placed_resource = nullptr;
    const unsigned committed_before = fake->committed_calls;
    std::printf("     entering slot 133 (CreatePlacedResourceX, six arguments after the device)\n");
    std::fflush(stdout);
    hr = vcall<HRESULT>(device, kDeviceCreatePlacedResourceX, kFakePlacementVa, &placed, std::uint64_t(0xFFFFFFFFull), &clear,
                        &__uuidof(ID3D12Resource), &placed_resource);
    check(SUCCEEDED(hr) && placed_resource != nullptr, "CreatePlacedResourceX (slot 133) returns an object");
    check(fake->committed_calls == committed_before + 1, "a texture the title places is made by the host as a committed resource");
    check(fake->seen_committed_heap_type == D3D12_HEAP_TYPE_DEFAULT, "in a DEFAULT heap");
    check(fake->seen_resource_state == static_cast<UINT>(D3D12_RESOURCE_STATE_COMMON), "its state 0xFFFFFFFF became COMMON, a state the PC runtime has");
    if (fake->last_resource) {
        check(fake->last_resource->desc.Width == 1920 && fake->last_resource->desc.Height == 1080 &&
                  fake->last_resource->desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM,
              "the host saw the shape the title asked for");
        check(fake->last_resource->desc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN, "the console's layout word was replaced by UNKNOWN for a texture");
        check(fake->last_resource->desc.Flags == D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, "the Xbox-only flag bit was dropped, the PC bit kept");
    }
    check(fake->seen_committed_clear_given && fake->seen_committed_clear.Format == DXGI_FORMAT_R8G8B8A8_UNORM && fake->seen_committed_clear.Color[3] == 1.0f,
          "a render target gets the clear value the title passed");
    check(static_cast<std::uint32_t>(placed.Layout) == kXboxTiledLayout &&
              static_cast<std::uint32_t>(placed.Flags) == (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | kXboxOnlyFlag),
          "the title's own description was not written");
    if (placed_resource && fake->last_resource) {
        check(host_behind(placed_resource) == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
              "what the title holds is the COM layer's proxy of the host resource");
        D3D12_RESOURCE_DESC got{};
        vcall<void>(placed_resource, 10, &got);
        check(got.Width == 1920 && got.Height == 1080, "the proxy can be called: GetDesc (slot 10) answers the host resource's shape");
    }
    if (placed_resource) vcall<ULONG>(placed_resource, kRelease);

    // A texture that is no render target or depth target gets no clear value, even when the title passed one; a buffer takes ROW_MAJOR.
    placed.Flags = static_cast<D3D12_RESOURCE_FLAGS>(kXboxOnlyFlag);
    void* sampled = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreatePlacedResourceX, kFakePlacementVa, &placed, std::uint64_t(0xFFFFFFFFull), &clear,
                        &__uuidof(ID3D12Resource), &sampled);
    check(SUCCEEDED(hr) && sampled != nullptr && fake->committed_calls == committed_before + 2, "a sampled texture is made too");
    check(!fake->seen_committed_clear_given, "no clear value for a texture that is no render or depth target");
    if (fake->last_resource) check(fake->last_resource->desc.Flags == D3D12_RESOURCE_FLAG_NONE, "only Xbox bits asked for: no PC flag is set");
    if (sampled) vcall<ULONG>(sampled, kRelease);

    D3D12_RESOURCE_DESC placed_buffer{};
    placed_buffer.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    placed_buffer.Width = 1u << 20;
    placed_buffer.Height = 1;
    placed_buffer.DepthOrArraySize = 1;
    placed_buffer.MipLevels = 1;
    placed_buffer.SampleDesc.Count = 1;
    placed_buffer.Layout = static_cast<D3D12_TEXTURE_LAYOUT>(1);
    placed_buffer.Flags = static_cast<D3D12_RESOURCE_FLAGS>(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | kXboxOnlyFlag);
    void* placed_buffer_resource = nullptr;
    hr = vcall<HRESULT>(device, kDeviceCreatePlacedResourceX, kFakePlacementVa, &placed_buffer, std::uint64_t(0xFFFFFFFFull),
                        static_cast<const D3D12_CLEAR_VALUE*>(nullptr), &__uuidof(ID3D12Resource), &placed_buffer_resource);
    check(SUCCEEDED(hr) && placed_buffer_resource != nullptr && fake->committed_calls == committed_before + 3, "a buffer the title places is made too");
    if (fake->last_resource) {
        check(fake->last_resource->desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && fake->last_resource->desc.Layout == D3D12_TEXTURE_LAYOUT_ROW_MAJOR &&
                  fake->last_resource->desc.Flags == D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS && fake->last_resource->desc.Width == (1u << 20),
              "the host saw a ROW_MAJOR buffer with the PC flag only");
    }
    if (placed_buffer_resource) vcall<ULONG>(placed_buffer_resource, kRelease);

    // Without a description the call is refused, the out pointer is cleared and the host is not asked.
    void* placed_none = reinterpret_cast<void*>(0x1);
    hr = vcall<HRESULT>(device, kDeviceCreatePlacedResourceX, kFakePlacementVa, static_cast<const D3D12_RESOURCE_DESC*>(nullptr),
                        std::uint64_t(0xFFFFFFFFull), &clear, &__uuidof(ID3D12Resource), &placed_none);
    check(FAILED(hr) && placed_none == nullptr && fake->committed_calls == committed_before + 3,
          "a placement without a description fails, clears the out pointer and never reaches the host");

    // Slot 76, the console's other committed-resource call: (heap, flags, desc, state, clear, riid, out). Its description carries the console's
    // layout word, and the console's initial state 0x6 for a texture is no PC state: the host is asked for the state of the texture's use.
    constexpr unsigned kDeviceCreateCommittedResourceX = 76;
    constexpr std::uint64_t kConsoleTextureInitialState = 0x6;
    D3D12_RESOURCE_DESC target = placed;
    target.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    target.Layout = static_cast<D3D12_TEXTURE_LAYOUT>(kXboxTiledLayout);
    void* target_resource = nullptr;
    const unsigned committed_before_76 = fake->committed_calls;
    std::printf("     entering slot 76 (the console's CreateCommittedResource, seven arguments after the device)\n");
    std::fflush(stdout);
    hr = vcall<HRESULT>(device, kDeviceCreateCommittedResourceX, &heap, std::uint64_t(0), &target, kConsoleTextureInitialState, &clear,
                        &__uuidof(ID3D12Resource), &target_resource);
    check(SUCCEEDED(hr) && target_resource != nullptr, "slot 76 returns an object");
    check(fake->committed_calls == committed_before_76 + 1, "it reached the host device's CreateCommittedResource");
    check(fake->seen_resource_state == static_cast<UINT>(D3D12_RESOURCE_STATE_RENDER_TARGET), "the console's state 0x6 became RENDER_TARGET for a render-target texture");
    if (fake->last_resource) {
        check(fake->last_resource->desc.Layout == D3D12_TEXTURE_LAYOUT_UNKNOWN && fake->last_resource->desc.Width == 1920 &&
                  fake->last_resource->desc.Flags == D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET,
              "the console's layout word became UNKNOWN; the shape and the PC flag arrived");
    }
    check(fake->seen_committed_clear_given, "the clear value arrived");
    check(static_cast<std::uint32_t>(target.Layout) == kXboxTiledLayout, "the title's own description was not written");
    if (target_resource && fake->last_resource)
        check(host_behind(target_resource) == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
              "what the title holds is the COM layer's proxy of the host resource");
    if (target_resource) vcall<ULONG>(target_resource, kRelease);

    std::printf("---- the title's resources done ----\n");
    std::fflush(stdout);
}

// The title's PresentX(plane_count, planes, params): queue slot 30, entered as guest code, with the presentation a recorder. What
// the title holds in ppResources is a COM-layer proxy; the presentation must be given the host object, in a copy, and the title's
// own memory must stay as it was.
void run_present(void* device, FakeDevice* fake, void* queue, void* root, unsigned present_slot) {
    std::printf("---- PresentX through the queue proxy (slot %u) ----\n", present_slot);
    std::fflush(stdout);
    PresentSpy spy;
    rt::d3d12_xs::PresentationHandler handler{};
    handler.context = &spy;
    handler.present_x = spy_present_x;
    check(rt::d3d12_xs::set_presentation_handler(device, &handler), "a presentation handler with PresentX is attached");

    // The proxy the title holds, standing for any COM-layer object a plane could hold: the unwrapping does not look at the kind.
    // (The root signature is used because its host object is known to be the fake's; a real resource is tried below.)
    void* const host_root = static_cast<void*>(static_cast<ID3D12RootSignature*>(fake->last_root));
    ID3D12Resource* held[1] = {reinterpret_cast<ID3D12Resource*>(root)};
    const D3D12_RECT source{0, 0, 1920, 1080};
    TitlePlane plane{};
    plane.Token = 0x1234;
    plane.ResourceCount = 1;
    plane.ppResources = held;
    plane.pSrcViewRects = &source;
    plane.ColorSpace = 12;
    plane.ScaleFilter = 2;
    plane.Flags = 3;
    const float params = 25.0f;  // the first four bytes of the title's parameter block: ImmediateThresholdPercent

    std::printf("     entering queue slot %u (PresentX), one plane\n", present_slot);
    std::fflush(stdout);
    HRESULT hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(1), &plane, &params);
    check(hr == S_OK, "PresentX reached the presentation and its answer came back to the title");
    check(spy.calls == 1 && spy.plane_count == 1, "it was called once, with one plane");
    check(spy.planes != nullptr && spy.planes != &plane, "the presentation got a copy of the planes, not the title's memory");
    check(spy.resources != nullptr && spy.resources != held, "the copy has its own array of resources");
    check(spy.first_resource == host_root, "the resource the presentation got is the host object, not the title's proxy");
    check(held[0] == reinterpret_cast<ID3D12Resource*>(root) && plane.ppResources == held,
          "the title's own plane and resource array were not written");
    check(spy.token == 0x1234 && spy.resource_count == 1 && spy.src_rects == &source && spy.color_space == 12 &&
              spy.scale_filter == 2 && spy.flags == 3,
          "the other fields of the plane arrived as the title set them");
    check(spy.params == &params, "the parameter block is passed on as it is");

    // No planes: a black frame; there is nothing to copy and no pointer is made up.
    spy = PresentSpy{};
    hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0));
    check(hr == S_OK && spy.calls == 1 && spy.plane_count == 0 && spy.planes == nullptr, "no planes: the presentation is called with none");

    // More resources than a plane can have (the presentation refuses any count but 1): refused here, nothing handed over.
    spy = PresentSpy{};
    plane.ResourceCount = 9;
    hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(1), &plane, &params);
    check(hr == DXGI_ERROR_UNSUPPORTED && spy.calls == 0, "a plane with 9 resources is refused (DXGI_ERROR_UNSUPPORTED), not passed on");
    plane.ResourceCount = 1;

    // More planes than the console has.
    spy = PresentSpy{};
    TitlePlane five[5] = {plane, plane, plane, plane, plane};
    hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(5), five, &params);
    check(hr == E_INVALIDARG && spy.calls == 0, "five planes are refused (E_INVALIDARG), not passed on");

    // A resource made through slot 27, as a title makes one: the answer is a COM-layer proxy, and presenting it gives the presentation
    // the fake resource.
    void* resource = make_resource(device);
    check(resource != nullptr && fake->last_resource != nullptr, "CreateCommittedResource (slot 27) returns an object");
    check(resource && fake->last_resource && host_behind(resource) == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
          "it is the COM layer's proxy of the fake resource");
    if (resource) {
        spy = PresentSpy{};
        held[0] = reinterpret_cast<ID3D12Resource*>(resource);
        hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(1), &plane, &params);
        check(hr == S_OK && spy.calls == 1 && fake->last_resource &&
                  spy.first_resource == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
              "presenting that resource gives the presentation the fake resource");
        vcall<ULONG>(resource, kRelease);
    }

    // The other layout's PresentX slot (30 and 32 are each other's) is no PresentX here. A queue whose presentation a handler manages (this one: the
    // handler was attached through set_presentation_handler) does not acknowledge a slot in the presentation range that no route leads to: it
    // answers E_NOTIMPL, so that nothing is presented and no window of the device's own is opened or a suspend is acknowledged by a guess.
    spy = PresentSpy{};
    held[0] = reinterpret_cast<ID3D12Resource*>(root);
    const unsigned other_slot = present_slot == kQueuePresentX ? kQueuePresentX + 2 : kQueuePresentX;
    hr = vcall<HRESULT>(queue, other_slot, std::uint64_t(1), &plane, &params);
    check(hr == E_NOTIMPL && spy.calls == 0,
          "the other layout's PresentX slot is no PresentX here: it presents nothing and answers E_NOTIMPL (the queue's presentation is managed by the caller)");

    check(rt::d3d12_xs::set_presentation_handler(device, nullptr), "the presentation handler is detached again");
    // A detached handler does not hand the queue back to the device's own presenter: the queue stays explicitly managed, and PresentX has nowhere to go.
    spy = PresentSpy{};
    hr = vcall<HRESULT>(queue, present_slot, std::uint64_t(1), &plane, &params);
    check(hr == E_NOTIMPL && spy.calls == 0,
          "with the handler detached PresentX answers E_NOTIMPL: no fallback to a window of the device's own, nothing presented");
    std::printf("---- PresentX done ----\n");
    std::fflush(stdout);
}
}  // namespace

#endif
