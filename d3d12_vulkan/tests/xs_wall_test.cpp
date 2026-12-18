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
//   - PresentX (queue slot 30) must hand the presentation a copy of the planes whose resources are the host's, never the proxies
//     the title holds (the presentation is host code that calls methods on them).
//
// No GPU and no title: the fakes are the generated stubs of d3d12_stubs.h with a few methods filled in. arm64 only: on x86-64
// the table entries are host functions and there is no wall to test. What is only worth knowing, not yet a promise, is printed
// as "info" (a real resource made through slot 27 and presented): it never fails the test, a crash does.
#include <windows.h>
#include <d3d12.h>

#include "d3d12_stubs.h"  // generated: the logging stubs of the D3D12 interfaces (the fakes derive from them)
#include "d3d12_xs_device.h"
#include "frame_pacer.h"
#include "register.h"

#include <gta6rt/com_proxy.hpp>
#include <gta6rt/frame_adapter.hpp>
#include <gta6rt/isa.h>
#include <gta6rt/shims.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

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
    UINT64 value;
    UINT64 signaled = 0;
    explicit FakeFence(UINT64 initial) : value(initial) {}
    FAKE_IUNKNOWN()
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
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override { return value; }
    HRESULT STDMETHODCALLTYPE Signal(UINT64 v) override {
        signaled = v;
        value = v;
        return S_OK;
    }
};

// A resource, for the plane a title presents (nothing here reads its contents).
struct FakeResource final : ID3D12ResourceStubs {
    FAKE_IUNKNOWN()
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

// The command objects of a frame: an allocator, a list, a queue.

struct FakeAllocator final : ID3D12CommandAllocatorStubs {
    unsigned resets = 0;
    FAKE_IUNKNOWN()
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
};

struct FakeQueue final : ID3D12CommandQueueStubs {
    unsigned executes = 0;
    UINT executed_count = 0;
    ID3D12CommandList* executed_first = nullptr;
    ID3D12Fence* signaled_fence = nullptr;
    UINT64 signaled_value = 0;
    FAKE_IUNKNOWN()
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
    }
    HRESULT STDMETHODCALLTYPE Signal(ID3D12Fence* fence, UINT64 value) override {
        signaled_fence = fence;
        signaled_value = value;
        return S_OK;
    }
};

// ---- the device ---------------------------------------------------------------------------------------------------

constexpr std::uintptr_t kUntouched = ~std::uintptr_t{0};
ID3D12RootSignature* untouched() { return reinterpret_cast<ID3D12RootSignature*>(kUntouched); }

struct FakeDevice final : ID3D12Device11Stubs {
    FAKE_IUNKNOWN()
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
        signature->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateCommittedResource(const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*,
                                                      D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE*, REFIID riid,
                                                      void** out) override {
        seen_resource_state = static_cast<UINT>(state);
        auto* resource = new FakeResource;
        const HRESULT hr = resource->QueryInterface(riid, out);
        if (SUCCEEDED(hr)) last_resource = resource;
        resource->Release();
        return hr;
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
constexpr unsigned kDeviceCreateComputePipelineState = 62;  // the Xbox slot: (desc, w2, w3, riid, out)
constexpr unsigned kDeviceCreatePipelineState = 86;         // the Xbox slot: (stream, riid, out)
constexpr unsigned kChildGetDevice = 7;                     // ID3D12DeviceChild::GetDevice, after IUnknown (3) and ID3D12Object (4)
constexpr unsigned kFenceSignal = 10;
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
void run_present(void* device, FakeDevice* fake, void* queue, void* root);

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
    if (frame.queue) run_present(device, fake, frame.queue, root);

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

// The title's PresentX(plane_count, planes, params): queue slot 30, entered as guest code, with the presentation a recorder. What
// the title holds in ppResources is a COM-layer proxy; the presentation must be given the host object, in a copy, and the title's
// own memory must stay as it was.
void run_present(void* device, FakeDevice* fake, void* queue, void* root) {
    std::printf("---- PresentX through the queue proxy ----\n");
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

    std::printf("     entering queue slot %u (PresentX), one plane\n", kQueuePresentX);
    std::fflush(stdout);
    HRESULT hr = vcall<HRESULT>(queue, kQueuePresentX, std::uint64_t(1), &plane, &params);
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
    hr = vcall<HRESULT>(queue, kQueuePresentX, std::uint64_t(0), std::uint64_t(0), std::uint64_t(0));
    check(hr == S_OK && spy.calls == 1 && spy.plane_count == 0 && spy.planes == nullptr, "no planes: the presentation is called with none");

    // More resources than a plane can have (the presentation refuses any count but 1): refused here, nothing handed over.
    spy = PresentSpy{};
    plane.ResourceCount = 9;
    hr = vcall<HRESULT>(queue, kQueuePresentX, std::uint64_t(1), &plane, &params);
    check(hr == DXGI_ERROR_UNSUPPORTED && spy.calls == 0, "a plane with 9 resources is refused (DXGI_ERROR_UNSUPPORTED), not passed on");
    plane.ResourceCount = 1;

    // More planes than the console has.
    spy = PresentSpy{};
    TitlePlane five[5] = {plane, plane, plane, plane, plane};
    hr = vcall<HRESULT>(queue, kQueuePresentX, std::uint64_t(5), five, &params);
    check(hr == E_INVALIDARG && spy.calls == 0, "five planes are refused (E_INVALIDARG), not passed on");

    // A resource made through slot 27, as a title makes one (it passed as a finding in CI at 37f72d8, so it is a check now): the answer is a
    // COM-layer proxy, and presenting it gives the presentation the fake resource.
    void* resource = make_resource(device);
    check(resource != nullptr && fake->last_resource != nullptr, "CreateCommittedResource (slot 27) returns an object");
    check(resource && fake->last_resource && host_behind(resource) == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
          "it is the COM layer's proxy of the fake resource");
    if (resource) {
        spy = PresentSpy{};
        held[0] = reinterpret_cast<ID3D12Resource*>(resource);
        hr = vcall<HRESULT>(queue, kQueuePresentX, std::uint64_t(1), &plane, &params);
        check(hr == S_OK && spy.calls == 1 && fake->last_resource &&
                  spy.first_resource == static_cast<void*>(static_cast<ID3D12Resource*>(fake->last_resource)),
              "presenting that resource gives the presentation the fake resource");
        vcall<ULONG>(resource, kRelease);
    }

    check(rt::d3d12_xs::set_presentation_handler(device, nullptr), "the presentation handler is detached again");
    std::printf("---- PresentX done ----\n");
    std::fflush(stdout);
}
}  // namespace

#endif
