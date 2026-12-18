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
//   - GetDevice on a host object must give back the device proxy the title already holds.
//
// No GPU and no title: the fakes are the generated stubs of d3d12_stubs.h with a few methods filled in. arm64 only: on x86-64
// the table entries are host functions and there is no wall to test.
//
// Built twice from this file: d3d12vk_xs_wall_test (the promises above, a failure fails the test) and, with XS_WALL_EXTRAS,
// d3d12vk_xs_wall_extra_test (what is only worth knowing for now: command allocators, lists and queues behind the proxies; its
// findings are printed as "info", and only a crash fails it).
#include <windows.h>
#include <d3d12.h>

#include "d3d12_stubs.h"  // generated: the logging stubs of the D3D12 interfaces (the fakes derive from them)
#include "d3d12_xs_device.h"
#include "register.h"

#include <gta6rt/com_proxy.hpp>
#include <gta6rt/frame_adapter.hpp>
#include <gta6rt/isa.h>
#include <gta6rt/shims.h>

#include <atomic>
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

// What the COM layer's proxy stands for: the host object behind a pointer the title holds, null for any other pointer.
void* host_behind(void* guest) { return gta6rt::com::host_pointer(reinterpret_cast<std::uint64_t>(guest)); }

#if defined(XS_WALL_EXTRAS)
void run_extras(void* device, FakeDevice* fake);
#endif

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

#if defined(XS_WALL_EXTRAS)
    std::printf("xs_wall_test (strict part): %d checks, %d failed\n", g_checks, g_failed);
    std::fflush(stdout);
    run_extras(device, fake);
#endif

    // ---- let go of everything; nothing may stay alive ----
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

#if defined(XS_WALL_EXTRAS)
namespace {
void run_extras(void*, FakeDevice*) {
    std::printf("xs_wall_test: no extras written yet\n");
}
}  // namespace
#endif

#endif
