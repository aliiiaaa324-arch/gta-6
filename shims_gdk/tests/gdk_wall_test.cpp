// The arm64 wall of the GDK shims, run for real below the title.
//
// On the iPhone the title is translated x86-64 code. It reaches the GDK shims in two ways, and neither had been entered by anything but
// host code: the exports it looks up with LoadLibraryExW and GetProcAddress (each is a thunk the ISA runs, which reads the Win64 frame
// and calls the typed host function), and the COM objects QueryApiImpl, DStorageGetFactory and the audio classes hand out, whose
// vtables must hold such thunks too. This program calls them the way the title does, by guest address through the ISA (FEXCore), and
// runs small x86-64 functions of its own (kGuestCode) where the title would hand the runtime a function: a task queue callback, an
// XAsync work and completion routine, an XAsync provider that calls back into the runtime (XAsyncSchedule, XAsyncComplete) and an error
// callback, a GameInput device and reading callback. What is checked:
//   - every table row and every COM slot has an arm64 adapter, and resolves through the registry as an export (a row without one is
//     not registered on arm64: the title would get a logging stub);
//   - the title's loader path: LoadLibraryExW("xgameruntime.dll") and GetProcAddress for the names xgameruntime.lib looks up;
//   - QueryApiImpl and the runtime objects it hands out (threading, error, feature, analytics, system), through their vtable slots;
//   - XTaskQueue: a callback of guest code runs on a pool thread (a TEB of its own), on the calling thread for a manual queue, and a
//     delayed one not early; XAsyncRun and XAsyncBegin with guest work, completion and provider code; XErrorReport reaching a guest
//     callback;
//   - a window only the GPU uses: numbers above the process's address space, whose pages host code reaches in the pool, and a DirectStorage
//     read into it;
//   - DirectStorage: DStorageGetFactory, CreateQueue1, OpenFile, CreateStatusArray, requests from a file and from memory, status
//     entries, the failure record, QueryInterface and the counts, and a fence the title holds being signalled;
//   - AcpHal: the object the title connects at boot, its commands, messages and the notification word on the APU heap;
//   - the sound endpoint behind CoCreateInstance: devices, properties, an event-driven IAudioClient stream with its services, and the
//     spatial stream with its objects;
//   - GameInput with a synthetic pad: blocking enumeration, readings, callbacks of guest code on a runtime thread and through a
//     dispatcher, the rumble, and the pad being unplugged.
//
// The data is made here (a file of known bytes under a scratch folder), never the title's. arm64 only: on x86-64 the table entries are
// host functions and there is no wall to test.
#include <windows.h>
#include <d3d12.h>

#include <gta6rt/com_proxy.hpp>
#include <gta6rt/frame_adapter.hpp>
#include <gta6rt/isa.h>
#include <gta6rt/os.h>
#include <gta6rt/shims.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#if defined(__x86_64__)

int main() {
    std::printf("gdk_xs_wall_test: arm64 only (on x86-64 the table entries are host functions)\n");
    return 0;
}

#else

#include <dirent.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <objbase.h>
#include <propidl.h>
#include <propsys.h>
#include <spatialaudioclient.h>

#include "dstorage_xs_abi.h"
#include "gameinput_abi.h"
#include "gameinput_backend.h"
#include "gdk_title_memory.h"
#include "gdk_register.h"
#include "guest_vtable.h"
#include "shims.h"
#include "silent_audio.h"

namespace {

using namespace dsx;

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
}
// What is worth knowing but not yet a promise: printed, never counted as a failure.
void info(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "info (as hoped)    " : "info (NOT as hoped)", what);
    std::fflush(stdout);
}

// ---- x86-64 code of this test ----------------------------------------------------------------------------------------------
//
// Seven Win64 functions, assembled once (Intel syntax, no relocations) and kept as bytes so the build needs no x86 assembler. Each one
// records what it was called with and where it ran: gs:[0x30] is the thread's TEB, which only a thread the runtime attached to the
// guest has. Offsets: gdk_cb 0x00, gdk_work 0x20, gdk_done 0x40, gdk_error_cb 0x60, gdk_provider 0x80, gdk_device_cb 0xE0,
// gdk_reading_cb 0x140.
//
//   gdk_cb(void* context, bool canceled)                  XTaskQueueCallback; context = CbCtx
//       lock inc [rcx]; [rcx+4] = dl; [rcx+8] = gs:[0x30]
//   gdk_work(XAsyncBlock* block) -> HRESULT                XAsyncWork; block->context = AsyncCtx
//       work_calls++; work_teb = gs:[0x30]; return work_hr
//   gdk_done(XAsyncBlock* block)                          XAsyncCompletionRoutine; block->context = AsyncCtx
//       done_calls++; done_teb = gs:[0x30]
//   gdk_error_cb(HRESULT hr, const char* message, void* context) -> bool     XErrorCallback; context (r8) = ErrCtx
//       calls++; hr = ecx; message = rdx; return true
//   gdk_provider(XAsyncOp op, const XAsyncProviderData* data) -> HRESULT      XAsyncProvider; data->context = ProviderCtx
//       ops |= 1 << op; calls++
//       Begin:     (*schedule)(data->async, 0)                       the runtime's XAsyncSchedule, called as the title would
//       DoWork:    dowork_teb = gs:[0x30]; (*complete)(data->async, hr, size)      XAsyncComplete
//       GetResult: *(uint64_t*)data->buffer = result
//   gdk_device_cb(token, void* context, IGameInputDevice* device, uint64_t timestamp, status current, status previous)
//       context = DeviceCtx: the arguments, gs:[0x30], and (*device)->slot[4](device), GetDeviceStatus through the pointer it was given;
//       calls++ last
//   gdk_reading_cb(token, void* context, IGameInputReading* reading, bool overrun)
//       context = ReadingCtx: the arguments, gs:[0x30], slot[22](reading, &state), GetGamepadState, and slot[1], AddRef: the title keeps the
//       reading; calls++ last
const unsigned char kGuestCode[] = {
    0xf0, 0xff, 0x01, 0x0f, 0xb6, 0xc2, 0x89, 0x41, 0x04, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0x00, 0x00, 0x00, 0x48, 0x89, 0x41, 0x08,
    0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x48, 0x8b, 0x51, 0x08, 0xf0, 0xff, 0x02, 0x65, 0x48, 0x8b, 0x04, 0x25,
    0x30, 0x00, 0x00, 0x00, 0x48, 0x89, 0x42, 0x08, 0x8b, 0x42, 0x04, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x48, 0x8b,
    0x51, 0x08, 0xf0, 0xff, 0x42, 0x10, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0x00, 0x00, 0x00, 0x48, 0x89, 0x42, 0x18, 0x31, 0xc0, 0xc3,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xf0, 0x41, 0xff, 0x00, 0x41, 0x89, 0x48, 0x04, 0x49, 0x89, 0x50, 0x08, 0xb8, 0x01,
    0x00, 0x00, 0x00, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x53, 0x48, 0x83, 0xec,
    0x20, 0x48, 0x8b, 0x5a, 0x18, 0xb8, 0x01, 0x00, 0x00, 0x00, 0xd3, 0xe0, 0xf0, 0x09, 0x43, 0x18, 0xf0, 0xff, 0x43, 0x1c, 0x83, 0xf9,
    0x01, 0x74, 0x0b, 0x77, 0x25, 0x48, 0x8b, 0x0a, 0x31, 0xd2, 0xff, 0x13, 0xeb, 0x2c, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0x00, 0x00,
    0x00, 0x48, 0x89, 0x43, 0x20, 0x48, 0x8b, 0x0a, 0x44, 0x8b, 0x43, 0x14, 0x8b, 0x53, 0x10, 0xff, 0x53, 0x08, 0xeb, 0x10, 0x83, 0xf9,
    0x02, 0x75, 0x0b, 0x48, 0x8b, 0x43, 0x28, 0x48, 0x8b, 0x4a, 0x10, 0x48, 0x89, 0x01, 0x31, 0xc0, 0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3,
    0xcc, 0xcc, 0xcc, 0xcc,
    0x53, 0x48, 0x83, 0xec, 0x20, 0x48, 0x89, 0xd3, 0x48, 0x89, 0x4b, 0x08, 0x4c, 0x89, 0x43, 0x10, 0x4c, 0x89, 0x4b, 0x18, 0x8b, 0x44,
    0x24, 0x50, 0x89, 0x43, 0x20, 0x8b, 0x44, 0x24, 0x58, 0x89, 0x43, 0x24, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0x00, 0x00, 0x00, 0x48,
    0x89, 0x43, 0x28, 0x4c, 0x89, 0xc1, 0x48, 0x8b, 0x01, 0xff, 0x50, 0x20, 0x89, 0x43, 0x30, 0xf0, 0xff, 0x03, 0x48, 0x83, 0xc4, 0x20,
    0x5b, 0xc3, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc,
    0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x53, 0x56, 0x48, 0x83, 0xec, 0x28, 0x48, 0x89, 0xd3, 0x4c, 0x89, 0xc6, 0x41, 0x0f,
    0xb6, 0xc1, 0x89, 0x43, 0x04, 0x48, 0x89, 0x4b, 0x08, 0x4c, 0x89, 0x43, 0x10, 0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0x00, 0x00, 0x00,
    0x48, 0x89, 0x43, 0x18, 0x48, 0x89, 0xf1, 0x48, 0x8d, 0x53, 0x20, 0x48, 0x8b, 0x01, 0xff, 0x90, 0xb0, 0x00, 0x00, 0x00, 0x0f, 0xb6,
    0xc0, 0x89, 0x43, 0x3c, 0x48, 0x89, 0xf1, 0x48, 0x8b, 0x01, 0xff, 0x50, 0x08, 0x89, 0x43, 0x40, 0xf0, 0xff, 0x03, 0x48, 0x83, 0xc4,
    0x28, 0x5e, 0x5b, 0xc3,
};
static_assert(sizeof(kGuestCode) == 404, "the seven functions");
constexpr size_t kOffCb = 0x00, kOffWork = 0x20, kOffDone = 0x40, kOffErrorCb = 0x60, kOffProvider = 0x80, kOffDeviceCb = 0xE0,
                 kOffReadingCb = 0x140;

// What the functions above write (the layouts they were assembled against).
struct CbCtx {
    uint32_t calls;
    uint32_t canceled;
    uint64_t teb;
};
struct AsyncCtx {
    uint32_t work_calls;
    uint32_t work_hr;
    uint64_t work_teb;
    uint32_t done_calls;
    uint32_t pad;
    uint64_t done_teb;
};
struct ErrCtx {
    uint32_t calls;
    uint32_t hr;
    uint64_t message;
};
struct ProviderCtx {
    uint64_t schedule_fn;
    uint64_t complete_fn;
    uint32_t hr;
    uint32_t size;
    uint32_t ops;
    uint32_t calls;
    uint64_t dowork_teb;
    uint64_t result;
};
struct DeviceCtx {
    uint32_t calls;
    uint32_t pad;
    uint64_t token;
    uint64_t device;
    uint64_t timestamp;
    uint32_t current;
    uint32_t previous;
    uint64_t teb;
    uint32_t status;  // what the device answered inside the callback
    uint32_t pad2;
};
struct ReadingCtx {
    uint32_t calls;
    uint32_t overrun;
    uint64_t token;
    uint64_t reading;
    uint64_t teb;
    gi::GameInputGamepadState state;
    uint32_t answered;
    uint32_t refs;
    uint32_t pad;
};
static_assert(sizeof(CbCtx) == 16 && sizeof(AsyncCtx) == 32 && sizeof(ErrCtx) == 16 && sizeof(ProviderCtx) == 48, "layouts");
static_assert(sizeof(DeviceCtx) == 0x38 && offsetof(DeviceCtx, status) == 0x30 && sizeof(ReadingCtx) == 0x48 && offsetof(ReadingCtx, answered) == 0x3C,
              "layouts");

// The XAsyncBlock of xtaskqueue/Include/XAsync.h: queue, context, completion routine, then 32 bytes the runtime owns.
struct AsyncBlock {
    void* queue;
    void* context;
    uint64_t callback;
    unsigned char internal[32];
};
static_assert(sizeof(AsyncBlock) == 56, "XAsyncBlock");

// XTaskQueueDispatchMode and XTaskQueuePort.
constexpr uint32_t kManual = 0, kThreadPool = 1;
constexpr uint32_t kPortWork = 0;
// XAsyncOp: Begin, DoWork, GetResult, Cancel, Cleanup.
constexpr uint32_t kOpBegin = 0, kOpDoWork = 1, kOpGetResult = 2;

uint32_t load(const uint32_t& v) { return __atomic_load_n(&v, __ATOMIC_ACQUIRE); }

template <class F>
bool wait_for(F done, int timeout_ms = 10000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

// ---- calling the way the title does ---------------------------------------------------------------------------------------

template <class R, class... A>
R gcall(gta6rt_gva target, A... args) {
    return gta6rt::guest::call<R, A...>(target, args...);
}

// Slot `slot` of `object`'s table, entered as guest code.
template <class R, class... A>
R vcall(void* object, unsigned slot, A... args) {
    void** table = *reinterpret_cast<void***>(object);
    return gta6rt::guest::call<R, void*, A...>(reinterpret_cast<gta6rt_gva>(table[slot]), object, args...);
}

// The guest address the registry serves for dll!name: 0 when nothing is registered under it (a DATA guess never gets a stub).
gta6rt_gva guest_export(const char* dll, const char* name) {
    gta6rt_import_ref ref{};
    ref.dll = dll;
    ref.name = name;
    ref.kind_guess = GTA6RT_IMPORT_DATA;
    gta6rt_import_binding binding{};
    return gta6rt_shims_import_resolver(nullptr, &ref, &binding) == GTA6RT_OK ? binding.address : 0;
}

constexpr unsigned kQueryInterface = 0, kAddRef = 1, kRelease = 2;

// ---- memory the guest code and its data live in ----------------------------------------------------------------------------

unsigned char* g_code = nullptr;  // the seven functions, registered as guest code
unsigned char* g_data = nullptr;  // their contexts, on pages of their own
size_t g_data_used = 0;

gta6rt_gva code(size_t offset) { return reinterpret_cast<gta6rt_gva>(g_code) + offset; }

template <class T>
T* make() {
    g_data_used = (g_data_used + 63) & ~size_t{63};
    T* p = reinterpret_cast<T*>(g_data + g_data_used);
    g_data_used += sizeof(T);
    std::memset(p, 0, sizeof(T));
    return p;
}

bool map_memory() {
    void* c = ::mmap(nullptr, 16384, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    void* d = ::mmap(nullptr, 65536, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (c == MAP_FAILED || d == MAP_FAILED) return false;
    g_code = static_cast<unsigned char*>(c);
    g_data = static_cast<unsigned char*>(d);
    std::memcpy(g_code, kGuestCode, sizeof kGuestCode);
    return gta6rt_isa_register_guest_code(reinterpret_cast<gta6rt_gva>(g_code), 16384) == GTA6RT_OK;
}

// The TEB guest code sees on this thread.
uint64_t current_teb() {
    auto* c = make<CbCtx>();
    gcall<void>(code(kOffCb), static_cast<void*>(c), false);
    return c->teb;
}

// ---- a fence the title holds ----------------------------------------------------------------------------------------------

// The host fence a DirectStorage queue signals, behind a proxy the COM layer's registry knows (what the title holds once the D3D12 layer
// has made it a proxy): its Signal is what a completed queue reaches.
struct FakeFence final : ID3D12Fence {
    std::atomic<ULONG> refs{1};
    std::atomic<UINT64> value{0};
    std::atomic<int> signals{0};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override {
        if (out) *out = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --refs;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT*, void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetName(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID, void** out) override {
        if (out) *out = nullptr;
        return E_NOINTERFACE;
    }
    UINT64 STDMETHODCALLTYPE GetCompletedValue() override { return value.load(); }
    HRESULT STDMETHODCALLTYPE SetEventOnCompletion(UINT64, HANDLE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Signal(UINT64 v) override {
        value = v;
        ++signals;
        return S_OK;
    }
};

// ---- the runtime's class ids -----------------------------------------------------------------------------------------------

constexpr GUID kThreadingClass = {0x073b7dcb, 0x1fcf, 0x4030, {0x94, 0xbe, 0xe3, 0xc9, 0xeb, 0x62, 0x34, 0x28}};
constexpr GUID kErrorClass = {0x8ca467f7, 0x22e8, 0x4096, {0x84, 0x56, 0xbb, 0x8a, 0xa1, 0x3f, 0x79, 0xd8}};
constexpr GUID kFeatureClass = {0x8836fe87, 0xedb9, 0x4fe3, {0x8d, 0xad, 0x05, 0xf0, 0xd2, 0xcd, 0x5b, 0x40}};
constexpr GUID kAnalyticsClass = {0xb884675d, 0xb738, 0x4a9c, {0x81, 0x5d, 0x9a, 0x9a, 0x1e, 0x0c, 0x6c, 0x9b}};
constexpr GUID kSystemClass = {0xe349bd1a, 0xfc20, 0x4e40, {0xb9, 0x9c, 0x41, 0x78, 0xcc, 0x6b, 0x40, 0x9f}};
constexpr GUID kSystem5Iid = {0x1861cf2e, 0xe18b, 0x4834, {0xa9, 0xf5, 0xb4, 0xa4, 0xe6, 0xef, 0xb4, 0xcf}};
constexpr GUID kUnknownClass = {0x4c454f4e, 0x4944, 0x4100, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}};

// DirectStorage's interface ids are the console's, which are not public: any id a creating call is given for a kind is learned for it.
constexpr GUID kFactoryId = {0x0d5e0101, 0x2222, 0x4222, {0x82, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x01}};
constexpr GUID kQueueId = {0x0d5e0102, 0x2222, 0x4222, {0x82, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x02}};
constexpr GUID kFileId = {0x0d5e0103, 0x2222, 0x4222, {0x82, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x03}};
constexpr GUID kStatusId = {0x0d5e0104, 0x2222, 0x4222, {0x82, 0x22, 0x22, 0x22, 0x22, 0x22, 0x22, 0x04}};

// XSystemAnalyticsInfo: two versions of four u16, then two 64-byte strings.
struct AnalyticsInfo {
    uint16_t os_version[4];
    uint16_t hosting_os_version[4];
    char family[64];
    char form[64];
};
static_assert(sizeof(AnalyticsInfo) == 144, "XSystemAnalyticsInfo");

struct Bytes {
    char text[256];
};

struct ApiImplOptions {
    uint32_t unknown;
    BOOL is_inline;
    const char* game_config;
};

void terminated(void* flag) { static_cast<std::atomic<int>*>(flag)->store(1); }

// ---- 1. every row and slot has an adapter and resolves ------------------------------------------------------------------------

void check_registration() {
    struct Count {
        size_t rows = 0, no_adapter = 0, unresolved = 0;
        std::vector<std::string> missing;
    } count;
    rt::gdk::for_each_entry(
        [](void* user, const rt::shims::Entry& e) {
            auto* c = static_cast<Count*>(user);
            ++c->rows;
            const bool adapter = e.frame != nullptr;
            const bool resolves = guest_export(e.dll, e.name) != 0;
            if (!adapter) ++c->no_adapter;
            if (!resolves) ++c->unresolved;
            if (!adapter || !resolves)
                c->missing.push_back(std::string(e.dll) + "!" + e.name + (adapter ? " (not registered)" : " (no arm64 adapter)"));
        },
        &count);
    std::printf("     %zu table rows, %zu without an adapter, %zu not served as an export\n", count.rows, count.no_adapter, count.unresolved);
    for (size_t i = 0; i < count.missing.size() && i < 64; ++i) std::printf("       %s\n", count.missing[i].c_str());
    check(count.rows > 0 && count.no_adapter == 0, "every table row has an arm64 frame adapter");
    check(count.rows > 0 && count.unresolved == 0, "every table row is served to the loader as an export (no logging stub)");

    size_t vtables = 0, slots = 0, traps = 0, unset = 0, misplaced = 0;
    std::vector<std::string> trapped;
    for (const auto& record : rt::gdk::detail::vtable_registry()) {
        ++vtables;
        for (size_t i = 0; i < record.count; ++i) {
            ++slots;
            if (!record.slots[i].frame) {
                ++traps;
                trapped.push_back(record.slots[i].name);
            }
            if (!record.data[i]) ++unset;
            if (record.slots[i].index >= 0 && record.slots[i].index != static_cast<int>(i)) {
                ++misplaced;
                std::printf("       slot %zu holds %s, slot %d of its interface\n", i, record.slots[i].name, record.slots[i].index);
            }
        }
    }
    std::printf("     %zu COM vtables, %zu slots, %zu without an adapter\n", vtables, slots, traps);
    for (size_t i = 0; i < trapped.size() && i < 64; ++i) std::printf("       %s\n", trapped[i].c_str());
    check(vtables > 0 && unset == 0, "every COM vtable slot holds a guest address after registration");
    check(vtables > 0 && traps == 0, "every COM vtable slot has an arm64 frame adapter (a trap thunk would stop the title)");
    check(misplaced == 0, "every slot made from a C++ method sits where the interface has the method");
}

// ---- 2. the title's loader path --------------------------------------------------------------------------------------------

struct Runtime {
    gta6rt_gva init_ex2 = 0, query = 0, uninit = 0, report = 0;
};

Runtime check_loader() {
    Runtime rt{};
    const gta6rt_gva load_library = guest_export("kernel32.dll", "LoadLibraryExW");
    const gta6rt_gva get_proc = guest_export("kernel32.dll", "GetProcAddress");
    const gta6rt_gva last_error = guest_export("kernel32.dll", "GetLastError");
    check(load_library && get_proc && last_error, "the loader entry points (LoadLibraryExW, GetProcAddress, GetLastError) are served");
    if (!load_library || !get_proc || !last_error) return rt;
    void* module = gcall<void*>(load_library, u"xgameruntime.dll", static_cast<void*>(nullptr), uint32_t(0));
    check(module != nullptr, "LoadLibraryExW(xgameruntime.dll) gives the title a module handle");
    if (!module) return rt;
    const char* names[] = {"InitializeApiImpl", "InitializeApiImplEx", "InitializeApiImplEx2", "UninitializeApiImpl", "QueryApiImpl", "XErrorReport"};
    bool all = true;
    for (const char* n : names) {
        const gta6rt_gva a = gcall<gta6rt_gva>(get_proc, module, n);
        all = all && a != 0 && a == guest_export("xgameruntime.dll", n);
    }
    check(all, "GetProcAddress serves the six names xgameruntime.lib looks up, as the registry's own thunks");
    rt.init_ex2 = gcall<gta6rt_gva>(get_proc, module, "InitializeApiImplEx2");
    rt.query = gcall<gta6rt_gva>(get_proc, module, "QueryApiImpl");
    rt.uninit = gcall<gta6rt_gva>(get_proc, module, "UninitializeApiImpl");
    rt.report = gcall<gta6rt_gva>(get_proc, module, "XErrorReport");
    const gta6rt_gva none = gcall<gta6rt_gva>(get_proc, module, "NoSuchRuntimeFunction");
    check(none == 0 && gcall<uint32_t>(last_error) == 127, "GetProcAddress of an unserved name answers 0 and ERROR_PROC_NOT_FOUND");

    void* gps = gcall<void*>(load_library, u"gameplatformservices.dll", static_cast<void*>(nullptr), uint32_t(0));
    check(gps != nullptr, "LoadLibraryExW(gameplatformservices.dll) gives a handle too");
    if (gps) {
        const gta6rt_gva version = gcall<gta6rt_gva>(get_proc, gps, "GetApiVersionImpl");
        uint64_t a1 = 0, a2 = 0, b1 = 0, b2 = 0;
        const bool ok = version && gcall<HRESULT>(version, &a1, &a2) == S_OK && gcall<HRESULT>(version, &b1, &b2) == S_OK;
        check(ok && a1 && a2 && a1 == b1 && a2 == b2, "GetApiVersionImpl writes the same two non-zero versions on every call");
    }
    return rt;
}

// ---- 3. QueryApiImpl and the objects it hands out ---------------------------------------------------------------------------

constexpr unsigned kThreadingSlots = 31;     // IUnknown and XThreadingImpl's slots 3-30
constexpr uint32_t kRuntimeFeatures = 22;    // XGameRuntimeFeature's values

struct Objects {
    void* threading = nullptr;
    void* error = nullptr;
};

Objects check_runtime_objects(const Runtime& rt) {
    Objects out{};
    if (!rt.init_ex2 || !rt.query) return out;
    auto* options = make<ApiImplOptions>();
    options->unknown = 1;
    options->is_inline = FALSE;
    check(gcall<HRESULT>(rt.init_ex2, uint32_t(0x2410), uint32_t(0), char(2), options) == S_OK, "InitializeApiImplEx2 answers S_OK to a guest call");

    void* none = reinterpret_cast<void*>(1);
    const HRESULT refused = gcall<HRESULT>(rt.query, &kUnknownClass, &kUnknownClass, &none);
    check(refused == static_cast<HRESULT>(0x80070032) && none == nullptr, "QueryApiImpl refuses a class it does not serve (0x80070032) and clears the out pointer");

    const auto ask = [&](const GUID& cls, const GUID& iid) -> void* {
        void* p = nullptr;
        return gcall<HRESULT>(rt.query, &cls, &iid, &p) == S_OK ? p : nullptr;
    };
    out.threading = ask(kThreadingClass, kThreadingClass);
    out.error = ask(kErrorClass, kErrorClass);
    void* feature = ask(kFeatureClass, kFeatureClass);
    void* analytics = ask(kAnalyticsClass, kAnalyticsClass);
    void* system = ask(kSystemClass, kSystem5Iid);
    check(out.threading && out.error && feature && analytics && system, "QueryApiImpl hands out the threading, error, feature, analytics and system objects");
    check(out.threading && *reinterpret_cast<void***>(out.threading) != nullptr, "an object's first word is its table of guest addresses");

    if (out.threading) {
        const ULONG up = vcall<ULONG>(out.threading, kAddRef);
        const ULONG down = vcall<ULONG>(out.threading, kRelease);
        check(up == down + 1, "AddRef and Release through the table move the count by one");
        void* same = nullptr;
        const HRESULT qhr = vcall<HRESULT>(out.threading, kQueryInterface, &kThreadingClass, &same);
        check(qhr == S_OK && same == out.threading, "QueryInterface of the class id answers the same object");
        if (same) vcall<ULONG>(same, kRelease);
    }
    if (feature && out.threading) {
        // IXGameRuntimeFeatureImpl slot 3: is_feature_available(feature). XAsync is there; XDisplay is the console's and is not. The answer is
        // made from the class's own object, which must come out of it as it was: its table, and its count.
        const void* const* const table = *static_cast<const void* const**>(out.threading);
        const std::vector<const void*> slots(table, table + kThreadingSlots);
        const ULONG count = (vcall<ULONG>(out.threading, kAddRef), vcall<ULONG>(out.threading, kRelease));
        check(vcall<bool>(feature, 3, uint32_t(2)) == true, "feature slot 3: XAsync is available");
        check(vcall<bool>(feature, 3, uint32_t(4)) == false, "feature slot 3: XDisplay (console only) is not");
        unsigned available = 0;
        for (uint32_t f = 0; f < kRuntimeFeatures; ++f) available += vcall<bool>(feature, 3, f) ? 1 : 0;
        const ULONG after = (vcall<ULONG>(out.threading, kAddRef), vcall<ULONG>(out.threading, kRelease));
        check(available > 0 && available < kRuntimeFeatures && std::equal(slots.begin(), slots.end(), table) && after == count,
              "asking for all 22 features leaves the threading object's table and count as they were");
        vcall<ULONG>(feature, kRelease);
    }
    if (analytics) {
        auto* info = make<AnalyticsInfo>();
        std::memset(info, 0xEE, sizeof *info);
        void* answered = vcall<void*>(analytics, 3, static_cast<void*>(info));
        check(answered == info && std::strncmp(info->family, "Xbox", 4) == 0, "analytics slot 3 fills the struct the title gave and answers it (family Xbox)");
        vcall<ULONG>(analytics, kRelease);
    }
    if (system) {
        char* id = make<Bytes>()->text;
        size_t* used = make<size_t>();
        const HRESULT hr = vcall<HRESULT>(system, 4, size_t(16), id, used);
        check(hr == S_OK && *used == 7 && std::strcmp(id, "RETAIL") == 0, "system slot 4: the sandbox id is RETAIL (7 bytes with the terminator)");
        std::memset(id, 0, 256);
        *used = 0;
        const HRESULT hr3 = vcall<HRESULT>(system, 3, size_t(256), id, used);
        check(hr3 == S_OK && *used > 1 && *used <= 256, "system slot 3: the console id is written, with its size");
        check(vcall<bool>(system, 7, static_cast<void*>(nullptr)) == false, "system slot 7: a null handle is not valid");
        vcall<ULONG>(system, kRelease);
    }

    // The same data through the flat exports, with the struct coming back through the hidden pointer.
    const gta6rt_gva analytics_export = guest_export("xgameruntime.dll", "XSystemGetAnalyticsInfo");
    if (analytics_export) {
        const AnalyticsInfo flat = gcall<AnalyticsInfo>(analytics_export);
        check(std::strncmp(flat.family, "Xbox", 4) == 0, "XSystemGetAnalyticsInfo comes back through the hidden result pointer (family Xbox)");
    }
    const gta6rt_gva device_type = guest_export("xgameruntime.dll", "XSystemGetDeviceType");
    void* host_device_type = rt::shims::find("xgameruntime.dll", "XSystemGetDeviceType");
    if (device_type && host_device_type) {
        const uint32_t host = reinterpret_cast<uint32_t (*)()>(host_device_type)();
        check(gcall<uint32_t>(device_type) == host, "XSystemGetDeviceType answers the same to a guest call as to a host call");
    }
    return out;
}

// ---- 4. XTaskQueue and XAsync with guest code --------------------------------------------------------------------------------

void check_task_queue_and_async(const Objects& obj) {
    void* t = obj.threading;
    if (!t) {
        check(false, "the threading object is there to drive the queue and async slots");
        return;
    }
    const uint64_t main_teb = current_teb();
    check(main_teb != 0, "guest code of this test runs and reads the main thread's TEB through gs:[0x30]");

    // A manual queue: the callback waits for a dispatch and runs on the thread that dispatches.
    void* manual = nullptr;
    check(vcall<HRESULT>(t, 12, kManual, kManual, &manual) == S_OK && manual, "XTaskQueueCreate (slot 12): a manual queue");
    auto* c1 = make<CbCtx>();
    check(vcall<HRESULT>(t, 18, manual, kPortWork, static_cast<void*>(c1), code(kOffCb)) == S_OK, "XTaskQueueSubmitCallback (slot 18) takes a callback that is guest code");
    check(load(c1->calls) == 0, "a manual queue does not run the callback before a dispatch");
    check(vcall<bool>(t, 16, manual, kPortWork, uint32_t(0)) == true, "XTaskQueueDispatch (slot 16) runs one and answers true");
    check(load(c1->calls) == 1 && c1->canceled == 0 && c1->teb == main_teb, "the guest callback ran once, not canceled, on the dispatching thread");
    check(vcall<bool>(t, 16, manual, kPortWork, uint32_t(0)) == false, "a second dispatch finds nothing and answers false");
    vcall<void>(t, 17, manual);

    // A thread-pool queue: the callback runs on a thread of the runtime's, which must have a TEB of its own.
    void* pool = nullptr;
    check(vcall<HRESULT>(t, 12, kThreadPool, kThreadPool, &pool) == S_OK && pool, "XTaskQueueCreate: a thread-pool queue");
    auto* c2 = make<CbCtx>();
    check(vcall<HRESULT>(t, 18, pool, kPortWork, static_cast<void*>(c2), code(kOffCb)) == S_OK, "a callback is submitted to the pool");
    check(wait_for([&] { return load(c2->calls) == 1; }), "the pool runs the guest callback");
    check(c2->teb != 0 && c2->teb != main_teb, "the pool thread that ran guest code has a TEB of its own");

    auto* c3 = make<CbCtx>();
    const auto start = std::chrono::steady_clock::now();
    check(vcall<HRESULT>(t, 19, pool, kPortWork, uint32_t(150), static_cast<void*>(c3), code(kOffCb)) == S_OK, "XTaskQueueSubmitDelayedCallback (slot 19) takes a delay and guest code");
    check(wait_for([&] { return load(c3->calls) == 1; }), "the delayed guest callback runs");
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    check(waited >= 100, "and not before its delay");
    std::printf("     delayed callback after %lld ms (asked 150)\n", static_cast<long long>(waited));

    // XAsyncRun: guest work on the work port, the guest completion routine on the completion port.
    auto* a1 = make<AsyncCtx>();
    a1->work_hr = 0;
    auto* b1 = make<AsyncBlock>();
    b1->queue = pool;
    b1->context = a1;
    b1->callback = code(kOffDone);
    check(vcall<HRESULT>(t, 6, static_cast<void*>(b1), code(kOffWork)) == S_OK, "XAsyncRun (slot 6) takes guest work and a guest completion routine");
    check(wait_for([&] { return load(a1->done_calls) == 1; }), "the work and then the completion routine ran");
    check(load(a1->work_calls) == 1 && a1->work_teb != 0 && a1->work_teb != main_teb, "the guest work ran once, on a pool thread");
    check(a1->done_teb != 0, "the guest completion routine ran with a TEB");
    check(vcall<HRESULT>(t, 3, static_cast<void*>(b1), false) == S_OK, "XAsyncGetStatus (slot 3) answers the work's S_OK");

    auto* a2 = make<AsyncCtx>();
    a2->work_hr = static_cast<uint32_t>(E_FAIL);
    auto* b2 = make<AsyncBlock>();
    b2->queue = pool;
    b2->context = a2;
    b2->callback = code(kOffDone);
    check(vcall<HRESULT>(t, 6, static_cast<void*>(b2), code(kOffWork)) == S_OK, "a second XAsyncRun, its work answering E_FAIL");
    check(wait_for([&] { return load(a2->done_calls) == 1; }), "its completion routine ran");
    check(vcall<HRESULT>(t, 3, static_cast<void*>(b2), false) == E_FAIL, "the status is the work's own HRESULT");

    // XAsyncBegin: a provider of guest code that calls the runtime's XAsyncSchedule and XAsyncComplete from inside guest code.
    auto* pc = make<ProviderCtx>();
    pc->schedule_fn = guest_export("xgameruntime.dll", "XAsyncSchedule");
    pc->complete_fn = guest_export("xgameruntime.dll", "XAsyncComplete");
    pc->hr = 0;
    pc->size = 8;
    pc->result = 0x1EA0FEED1EA0FEEDull;
    auto* a3 = make<AsyncCtx>();
    auto* b3 = make<AsyncBlock>();
    b3->queue = pool;
    b3->context = a3;
    b3->callback = code(kOffDone);
    check(pc->schedule_fn && pc->complete_fn, "XAsyncSchedule and XAsyncComplete are served as guest addresses");
    static const char kIdentity[] = "gdk_wall_test";
    const HRESULT begin = vcall<HRESULT>(t, 7, static_cast<void*>(b3), static_cast<void*>(pc), static_cast<const void*>(kIdentity), kIdentity, code(kOffProvider));
    check(begin == S_OK, "XAsyncBegin (slot 7) with a provider that is guest code");
    check(wait_for([&] { return load(a3->done_calls) == 1; }), "the provider scheduled its work, completed it, and the completion routine ran");
    check((load(pc->ops) & (1u << kOpBegin)) != 0 && (load(pc->ops) & (1u << kOpDoWork)) != 0, "the provider was called with Begin and DoWork");
    check(pc->dowork_teb != 0 && pc->dowork_teb != main_teb, "DoWork ran on a pool thread, which called XAsyncComplete from guest code");
    uint64_t* result = make<uint64_t>();
    size_t* used = make<size_t>();
    const HRESULT got = vcall<HRESULT>(t, 11, static_cast<void*>(b3), static_cast<const void*>(kIdentity), size_t(8), static_cast<void*>(result), used);
    check(got == S_OK && *used == 8 && *result == pc->result, "XAsyncGetResult (slot 11) calls the provider's GetResult, which writes the buffer");
    check((load(pc->ops) & (1u << kOpGetResult)) != 0, "the provider saw GetResult");

    // XErrorReport reaches a callback of guest code (the error object's slot 4 sets it).
    if (obj.error) {
        auto* e = make<ErrCtx>();
        vcall<void>(obj.error, 4, code(kOffErrorCb), static_cast<void*>(e));
        const char* message = "gdk wall test report";
        check(vcall<HRESULT>(obj.error, 3, static_cast<uint32_t>(E_FAIL), message) == S_OK, "the error object's report slot (3) answers S_OK");
        check(load(e->calls) == 1 && e->hr == static_cast<uint32_t>(E_FAIL) && e->message == reinterpret_cast<uint64_t>(message),
              "the error callback of guest code got the HRESULT and the message the title reported");
        vcall<void>(obj.error, 4, static_cast<uint64_t>(0), static_cast<void*>(nullptr));
    }

    std::atomic<int> gone{0};
    vcall<HRESULT>(t, 22, pool, false, static_cast<void*>(&gone), reinterpret_cast<void*>(&terminated));
    info(wait_for([&] { return gone.load() == 1; }, 5000), "the pool queue terminated and reported it");
    vcall<void>(t, 17, pool);
}

// ---- 5. DirectStorage -----------------------------------------------------------------------------------------------------------

std::string g_game;

// The scratch folder goes when the test ends (system() is not available on iOS, so this walks it).
void remove_tree(const std::string& path) {
    if (DIR* d = ::opendir(path.c_str())) {
        while (const dirent* e = ::readdir(d)) {
            const std::string name = e->d_name;
            if (name == "." || name == "..") continue;
            const std::string child = path + "/" + name;
            struct stat st {};
            if (::lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) remove_tree(child);
            else ::unlink(child.c_str());
        }
        ::closedir(d);
    }
    ::rmdir(path.c_str());
}

bool make_file(const std::string& path, const std::vector<unsigned char>& bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    return ok;
}

// IDStorageFactoryX2: 3 CreateQueue, 4 OpenFile, 5 CreateStatusArray, 6 SetCpuAffinity, 7 SetDebugFlags, 8 SetStagingBufferSize, 9 GetStats,
// 10 CreateQueue1. IDStorageQueueX2: 3 EnqueueRequest, 4 EnqueueStatus, 5 EnqueueSignal, 6 Submit, 7 CancelRequestsWithTag, 8 Close,
// 9 GetErrorEvent, 10 RetrieveErrorRecord, 11 Query, 12 EnqueueSetEvent, 13 Query1. File: 3 Close, 4 GetHandle. Status array: 3 IsComplete,
// 4 GetHResult.
constexpr unsigned kFactoryCreateQueue1 = 10, kFactoryOpenFile = 4, kFactoryCreateStatusArray = 5, kFactoryGetStats = 9;
constexpr unsigned kQueueEnqueueRequest = 3, kQueueEnqueueStatus = 4, kQueueEnqueueSignal = 5, kQueueSubmit = 6, kQueueClose = 8,
                   kQueueRetrieveErrorRecord = 10, kQueueQuery1 = 13;
constexpr unsigned kFileClose = 3, kStatusIsComplete = 3, kStatusGetHResult = 4;

// The title's 16 GiB stream window (protect 0x801: no CPU access, for the GPU) does not fit in an iPhone process beside its other memory.
constexpr uint64_t kXPage = 0x10000, kGpuWindowBytes = 16ull << 30;
unsigned char *g_gpu_window = nullptr, *g_cpu_window = nullptr;  // the same four pages: in reverse in the first, in order in the second

void check_gpu_window() {
    ::setenv("GTA6RT_XMEM_GPU_WINDOWS_OUTSIDE", "1", 1);  // what an iPhone does without being told
    const gta6rt_gva alloc = guest_export("xmem.dll", "XMemVirtualAlloc"), pages = guest_export("xmem.dll", "XMemAllocatePhysicalPages"),
                     map = guest_export("xmem.dll", "XMemMapPhysicalPages"), query = guest_export("kernel32.dll", "VirtualQuery");
    check(alloc && pages && map && query, "the memory exports are served");
    if (!alloc || !pages || !map || !query) return;
    constexpr uint32_t kReserve64k = 0x20402000;  // MEM_RESERVE in the 64 KiB page mode: a window
    void* const none = nullptr;
    auto* gpu = gcall<unsigned char*>(alloc, none, size_t(kGpuWindowBytes), kReserve64k, uint64_t(1), uint32_t(0x801));
    auto* second = gcall<unsigned char*>(alloc, none, size_t(kXPage), kReserve64k, uint64_t(1), uint32_t(0x801));
    auto* cpu = gcall<unsigned char*>(alloc, none, size_t(4 * kXPage), kReserve64k, uint64_t(1), uint32_t(4));
    const auto at = reinterpret_cast<uintptr_t>(gpu);
    check(gpu && gta6rt_vm_outside_overlaps(at, at + kGpuWindowBytes), "a 16 GiB window for the GPU alone gets numbers outside the process");
    check(second && (second >= gpu + kGpuWindowBytes || second + kXPage <= gpu), "a second one does not overlap it");
    check(cpu && !gta6rt_vm_outside_overlaps(reinterpret_cast<uintptr_t>(cpu), reinterpret_cast<uintptr_t>(cpu) + 1), "a window the CPU uses is memory of the process");
    if (!gpu || !cpu) return;

    auto* count = make<uint64_t>();
    auto* numbers = make<std::array<uint64_t, 8>>();
    *count = 4;
    check(gcall<int>(pages, uint64_t(0), count, numbers->data()) == 1 && *count == 4, "four physical pages are allocated");
    for (size_t i = 0; i < 4; ++i) (*numbers)[7 - i] = (*numbers)[i];
    check(gcall<void*>(map, gpu + kXPage, uint64_t(4), numbers->data() + 4) == gpu + kXPage, "they are mapped in the window, in reverse");
    check(gcall<void*>(map, cpu, uint64_t(4), numbers->data()) == cpu, "and in the CPU's window, in order");

    auto* mbi = make<std::array<uint64_t, 6>>();
    const auto state_at = [&](unsigned char* p) {
        mbi->fill(0);
        return gcall<size_t>(query, static_cast<const void*>(p), mbi->data(), size_t(48)) == 48 ? uint32_t((*mbi)[4]) : 0u;
    };
    check(state_at(gpu) == 0x2000 && (*mbi)[3] == kXPage && (*mbi)[1] == at, "VirtualQuery: reserved up to the first mapped page");
    check(state_at(gpu + kXPage) == 0x1000 && (*mbi)[3] == 4 * kXPage, "committed over the four pages");
    check(state_at(gpu + 5 * kXPage) == 0x2000 && (*mbi)[3] == kGpuWindowBytes - 5 * kXPage, "reserved to the window's end");

    std::vector<unsigned char> in(3 * kXPage), out(3 * kXPage);
    for (size_t i = 0; i < in.size(); ++i) in[i] = static_cast<unsigned char>(i * 13 + i / 509);
    check(rt::gdk::guarded_copy(gpu + kXPage + 100, in.data(), in.size()), "a host copy into it crosses pages that are apart in the pool");
    bool same = true;
    for (size_t i = 0; i < in.size(); ++i) {
        const size_t where = i + 100;
        same = same && cpu[(3 - where / kXPage) * kXPage + where % kXPage] == in[i];
    }
    check(same, "and the CPU's window shows every byte on its page");
    check(rt::gdk::guarded_copy(out.data(), gpu + kXPage + 100, out.size()) && out == in, "a host copy out of it reads them back");
    check(!rt::gdk::guarded_copy(out.data(), gpu + 4 * kXPage, 2 * kXPage), "one that runs past the mapped pages fails instead of crashing");
    check(gcall<void*>(map, gpu + 4 * kXPage, uint64_t(1), none) == gpu + 4 * kXPage && state_at(gpu + 4 * kXPage) == 0x2000 &&
              !rt::gdk::guarded_copy(out.data(), gpu + 4 * kXPage, 1),
          "an unmapped page is gone for the host too");
    g_gpu_window = gpu + kXPage;
    g_cpu_window = cpu;
}

void check_gpu_window_released() {
    const gta6rt_gva release = guest_export("kernel32.dll", "VirtualFree"), query = guest_export("kernel32.dll", "VirtualQuery");
    if (!g_gpu_window || !release || !query) return;
    unsigned char* gpu = g_gpu_window - kXPage;
    auto* mbi = make<std::array<uint64_t, 6>>();
    check(gcall<int>(release, gpu, size_t(0), uint32_t(0x8000)) == 1, "the window is released");
    check(gcall<size_t>(query, static_cast<const void*>(gpu), mbi->data(), size_t(48)) == 48 && uint32_t((*mbi)[4]) == 0x10000, "and its numbers are free");
}

void check_dstorage() {
    const gta6rt_gva get_factory = guest_export("dstorage_xs.dll", "DStorageGetFactory");
    check(get_factory != 0, "DStorageGetFactory is served as dstorage_xs.dll's export");
    if (!get_factory) return;

    // The file the requests read: 70000 bytes of a known pattern, under the folder the path mapping calls GAME:.
    std::vector<unsigned char> bytes(70000);
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<unsigned char>((i * 31 + i / 251) & 0xFF);
    check(make_file(g_game + "/data/wall.bin", bytes), "the scratch file is written");

    void* factory = nullptr;
    check(gcall<HRESULT>(get_factory, &kFactoryId, &factory) == S_OK && factory, "DStorageGetFactory through the thunk gives the title a factory");
    if (!factory) return;
    check(*reinterpret_cast<void***>(factory) != nullptr, "the factory's first word is a table of guest addresses");
    const ULONG up = vcall<ULONG>(factory, kAddRef);
    check(up >= 2 && vcall<ULONG>(factory, kRelease) == up - 1, "AddRef and Release on the factory move the host count");
    void* again = nullptr;
    check(gcall<HRESULT>(get_factory, &kFactoryId, &again) == S_OK && again == factory, "a second DStorageGetFactory answers the same object");
    if (again) vcall<ULONG>(again, kRelease);

    // A queue that reads files, a queue that copies memory, a status array of five, and the file.
    auto* desc = make<DSTORAGE_QUEUE_DESC1>();
    desc->SourceType = DSTORAGE_REQUEST_SOURCE_FILE;
    desc->Capacity = 0x80;
    desc->Priority = DSTORAGE_PRIORITY_NORMAL;
    desc->Name = "gdk-wall-file";
    void* queue = nullptr;
    check(vcall<HRESULT>(factory, kFactoryCreateQueue1, static_cast<const void*>(desc), &kQueueId, &queue) == S_OK && queue,
          "CreateQueue1 (slot 10) hands back a queue the title can call");
    auto* mdesc = make<DSTORAGE_QUEUE_DESC1>();
    mdesc->SourceType = DSTORAGE_REQUEST_SOURCE_MEMORY;
    mdesc->Capacity = 0x80;
    mdesc->Priority = DSTORAGE_PRIORITY_REALTIME;  // the only priority a memory queue may have
    mdesc->Name = "gdk-wall-memory";
    void* mqueue = nullptr;
    check(vcall<HRESULT>(factory, kFactoryCreateQueue1, static_cast<const void*>(mdesc), &kQueueId, &mqueue) == S_OK && mqueue && mqueue != queue,
          "a second queue, for memory sources, is another object");
    void* status = nullptr;
    check(vcall<HRESULT>(factory, kFactoryCreateStatusArray, uint32_t(5), "gdk-wall", &kStatusId, &status) == S_OK && status,
          "CreateStatusArray (slot 5) hands back a status array");
    void* file = nullptr;
    check(vcall<HRESULT>(factory, kFactoryOpenFile, u"GAME:\\data\\wall.bin", &kFileId, &file) == S_OK && file, "OpenFile (slot 4) opens a path under GAME:");
    void* missing = reinterpret_cast<void*>(1);
    const HRESULT mhr = vcall<HRESULT>(factory, kFactoryOpenFile, u"GAME:\\data\\no-such-file.bin", &kFileId, &missing);
    check(FAILED(mhr) && missing == nullptr, "OpenFile of a file that is not there fails and clears the out pointer");
    if (!queue || !mqueue || !status || !file) return;

    // The kinds do not mix: an id a queue was made with does not name a file.
    void* wrong = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(file, kQueryInterface, &kQueueId, &wrong) == E_NOINTERFACE && wrong == nullptr, "QueryInterface of a queue's id on a file is refused and clears the out pointer");
    void* same = nullptr;
    check(vcall<HRESULT>(queue, kQueryInterface, &kQueueId, &same) == S_OK && same == queue, "QueryInterface of the id a queue was made with answers the queue itself");
    if (same) vcall<ULONG>(same, kRelease);

    // A read from the file: 20000 bytes at offset 4096, into guest memory, then a status entry, then Submit.
    std::vector<unsigned char> out(20000, 0xEE);
    auto* request = make<DSTORAGE_REQUEST>();
    request->Options.AsUINT64 = 0;
    request->File = static_cast<IDStorageFileX*>(file);
    request->FileOffset = 4096;
    request->SourceSize = 20000;
    request->Destination = out.data();
    request->DestinationSize = 20000;
    request->CancellationTag = 7;
    vcall<void>(queue, kQueueEnqueueRequest, static_cast<const void*>(request));
    vcall<void>(queue, kQueueEnqueueStatus, status, uint32_t(0));
    vcall<void>(queue, kQueueSubmit);
    check(wait_for([&] { return vcall<bool>(status, kStatusIsComplete, uint32_t(0)); }), "the status entry completes");
    check(vcall<HRESULT>(status, kStatusGetHResult, uint32_t(0)) == S_OK, "its HRESULT is S_OK");
    check(std::memcmp(out.data(), bytes.data() + 4096, 20000) == 0, "the 20000 bytes read through the guest's file are the file's bytes at that offset");

    // The same read into the window only the GPU uses, across the two of its pages that lie apart in the pool.
    if (g_gpu_window) {
        auto* wrequest = make<DSTORAGE_REQUEST>();
        *wrequest = *request;
        wrequest->Destination = g_gpu_window + kXPage - 6000;
        vcall<void>(queue, kQueueEnqueueRequest, static_cast<const void*>(wrequest));
        vcall<void>(queue, kQueueEnqueueStatus, status, uint32_t(4));
        vcall<void>(queue, kQueueSubmit);
        check(wait_for([&] { return vcall<bool>(status, kStatusIsComplete, uint32_t(4)); }) && vcall<HRESULT>(status, kStatusGetHResult, uint32_t(4)) == S_OK,
              "a read into the GPU's window completes");
        check(std::memcmp(g_cpu_window + 4 * kXPage - 6000, bytes.data() + 4096, 6000) == 0 &&
                  std::memcmp(g_cpu_window + 2 * kXPage, bytes.data() + 4096 + 6000, 14000) == 0,
              "and the CPU's window shows the file's bytes on both pages");
    }

    // A copy from memory on the other queue: no file in the request.
    std::vector<unsigned char> source(9000), copy(9000, 0xEE);
    for (size_t i = 0; i < source.size(); ++i) source[i] = static_cast<unsigned char>(i * 7 + 3);
    auto* mrequest = make<DSTORAGE_REQUEST>();
    mrequest->Options.AsUINT64 = options::kSourceMemory;
    mrequest->Source = source.data();
    mrequest->SourceSize = 9000;
    mrequest->Destination = copy.data();
    mrequest->DestinationSize = 9000;
    vcall<void>(mqueue, kQueueEnqueueRequest, static_cast<const void*>(mrequest));
    vcall<void>(mqueue, kQueueEnqueueStatus, status, uint32_t(1));
    vcall<void>(mqueue, kQueueSubmit);
    check(wait_for([&] { return vcall<bool>(status, kStatusIsComplete, uint32_t(1)); }), "the memory queue's status entry completes");
    check(vcall<HRESULT>(status, kStatusGetHResult, uint32_t(1)) == S_OK && std::memcmp(copy.data(), source.data(), 9000) == 0, "the memory copy arrived intact");

    // A fence the title holds: a proxy of the COM layer's registry over a host fence, signalled when the queue reaches the entry.
    auto* fence = new FakeFence;
    fence->AddRef();  // the test's own reference; the proxy owns the one it was made with
    static const void* const kFenceTable[1] = {nullptr};
    static gta6rt::com::InterfaceDesc fence_desc{gta6rt::com::make_guid(0x0d5e0201, 0x3333, 0x4333, 0x83, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x01),
                                                 "FakeFence", kFenceTable, nullptr};
    bool existed = false;
    gta6rt::com::Proxy* fence_proxy = gta6rt::com::Registry::get().acquire(static_cast<void*>(fence), static_cast<IUnknown*>(fence), &fence_desc, true, &existed);
    vcall<void>(queue, kQueueEnqueueSignal, static_cast<void*>(fence_proxy), uint64_t(77));
    vcall<void>(queue, kQueueEnqueueStatus, status, uint32_t(2));
    vcall<void>(queue, kQueueSubmit);
    check(wait_for([&] { return vcall<bool>(status, kStatusIsComplete, uint32_t(2)); }), "a status entry after the fence signal completes");
    check(wait_for([&] { return fence->signals.load() >= 1; }) && fence->value.load() == 77, "EnqueueSignal signalled the host fence behind the guest's pointer with the value");

    // Failures: the record names what failed, with the title's own pointers.
    auto* bad = make<DSTORAGE_REQUEST>();
    bad->Options.AsUINT64 = 0;
    bad->File = reinterpret_cast<IDStorageFileX*>(static_cast<uintptr_t>(0x1000));  // not a file the factory made
    bad->FileOffset = 0;
    bad->SourceSize = 16;
    bad->Destination = out.data();
    bad->DestinationSize = 16;
    vcall<void>(queue, kQueueEnqueueRequest, static_cast<const void*>(bad));
    vcall<void>(queue, kQueueEnqueueStatus, status, uint32_t(3));
    vcall<void>(queue, kQueueSubmit);
    check(wait_for([&] { return vcall<bool>(status, kStatusIsComplete, uint32_t(3)); }), "the entry after a bad request still completes");
    auto* record = make<DSTORAGE_ERROR_RECORD>();
    std::memset(record, 0, sizeof *record);
    vcall<void>(queue, kQueueRetrieveErrorRecord, static_cast<void*>(record));
    check(record->FailureCount >= 1 && record->FirstFailure.HResult == E_DSTORAGE_INVALID_FILE_HANDLE && record->FirstFailure.CommandType == DSTORAGE_COMMAND_TYPE_REQUEST,
          "a request that names no file of the factory's fails with E_DSTORAGE_INVALID_FILE_HANDLE in the record");

    vcall<void>(queue, kQueueEnqueueStatus, status, uint32_t(99));  // past the array
    vcall<void>(queue, kQueueSubmit);
    check(wait_for([&] {
              std::memset(record, 0, sizeof *record);
              vcall<void>(queue, kQueueRetrieveErrorRecord, static_cast<void*>(record));
              return record->FailureCount >= 1;
          }),
          "a status entry past the array is recorded as a failure");
    check(record->FirstFailure.HResult == E_DSTORAGE_INDEX_BOUND && record->FirstFailure.CommandType == DSTORAGE_COMMAND_TYPE_STATUS, "with E_DSTORAGE_INDEX_BOUND for a status command");
    check(record->FirstFailure.Status.StatusArray == reinterpret_cast<IDStorageStatusArrayX*>(status) && record->FirstFailure.Status.Index == 99,
          "the record names the status array by the pointer the title passed, not the host's");

    vcall<void>(queue, kQueueEnqueueSignal, static_cast<void*>(nullptr), uint64_t(1));
    vcall<void>(queue, kQueueSubmit);
    check(wait_for([&] {
              std::memset(record, 0, sizeof *record);
              vcall<void>(queue, kQueueRetrieveErrorRecord, static_cast<void*>(record));
              return record->FailureCount >= 1;
          }),
          "a signal with no fence is recorded as a failure");
    check(record->FirstFailure.HResult == E_DSTORAGE_INVALID_FENCE, "with E_DSTORAGE_INVALID_FENCE");

    auto* info = make<DSTORAGE_QUEUE_INFO1>();
    std::memset(info, 0, sizeof *info);
    vcall<void>(queue, kQueueQuery1, static_cast<void*>(info));
    check(info->Desc.Capacity == 0x80 && info->Desc.SourceType == DSTORAGE_REQUEST_SOURCE_FILE, "Query1 (slot 13) writes the queue's description");
    auto* stats = make<DSTORAGE_STATS>();
    std::memset(stats, 0, sizeof *stats);
    vcall<void>(factory, kFactoryGetStats, static_cast<void*>(stats));
    check(stats->CurrentOpenFileCount >= 1 && stats->NormalPriorityStats.CurrentQueueCount >= 1 && stats->RealtimePriorityStats.CurrentQueueCount >= 1,
          "GetStats (slot 9) counts the open file and the two queues");

    // Everything is closed and released through the table; the host objects go when their counts do.
    vcall<void>(file, kFileClose);
    check(vcall<ULONG>(file, kRelease) == 0, "the last Release of a file answers 0");
    vcall<void>(queue, kQueueClose);
    check(vcall<ULONG>(queue, kRelease) == 0, "the last Release of a queue closes it and answers 0");
    vcall<void>(mqueue, kQueueClose);
    vcall<ULONG>(mqueue, kRelease);
    check(vcall<ULONG>(status, kRelease) == 0, "the last Release of a status array answers 0");
    vcall<ULONG>(factory, kRelease);

    gta6rt::com::Registry::get().release(fence_proxy);  // the host reference of the proxy
    check(fence->refs.load() == 1, "the proxy gave its host reference back");
    fence->Release();
}

// ---- 6. AcpHal ------------------------------------------------------------------------------------------------------------------

// What PopMessage writes (acphal.cpp's AcpMessage), and the SHAPE_CONTEXTS of the GDK: six counts, six arrays, six APU addresses.
struct AcpMessage {
    uint32_t kind, dropped, usec;
    uint32_t data[4];
};
struct ShapeContexts {
    uint32_t counts[6];
    void* arrays[6];
    uint64_t apu[6];
};
static_assert(sizeof(AcpMessage) == 28 && sizeof(ShapeContexts) == 120, "acphal.dll layouts");

void check_acphal() {
    const gta6rt_gva create = guest_export("acphal.dll", "AcpHalCreate");
    const gta6rt_gva create_heap = guest_export("acphal.dll", "ApuCreateHeap");
    const gta6rt_gva alloc = guest_export("acphal.dll", "ApuAlloc");
    const gta6rt_gva apu_free = guest_export("acphal.dll", "ApuFree");
    const gta6rt_gva map_apu = guest_export("acphal.dll", "ApuMapApuAddress");
    const gta6rt_gva alloc_contexts = guest_export("acphal.dll", "AcpHalAllocateShapeContexts");
    const gta6rt_gva release_contexts = guest_export("acphal.dll", "AcpHalReleaseShapeContexts");
    const bool served = create && create_heap && alloc && apu_free && map_apu && alloc_contexts && release_contexts;
    check(served, "AcpHalCreate, the APU heap and the SHAPE contexts are served as acphal.dll's exports");
    if (!served) return;

    check(gcall<HRESULT>(create, static_cast<void*>(nullptr)) == E_POINTER, "AcpHalCreate refuses no out pointer");
    void* hal = nullptr;
    check(gcall<HRESULT>(create, &hal) == S_OK && hal, "AcpHalCreate gives the title an object");
    if (!hal) return;

    // IAcpHal has no IUnknown: 0 Connect, 1 Disconnect, 2 SubmitCommand, 3 PopMessage, 4 GetNumMessages, 5 Release.
    auto* message = make<AcpMessage>();
    check(vcall<HRESULT>(hal, 1) == E_FAIL, "Disconnect (slot 1) before Connect fails");
    check(vcall<HRESULT>(hal, 0, uint32_t(0), uint32_t(16)) == E_INVALIDARG, "Connect (slot 0) with room for no commands is refused");
    check(vcall<HRESULT>(hal, 0, uint32_t(0x1000), uint32_t(0x1000)) == S_OK, "Connect (slot 0) with the title's own boot arguments");
    check(vcall<uint32_t>(hal, 4) == 0 && vcall<uint32_t>(hal, 3, static_cast<void*>(message)) == 0, "no messages yet (slots 4 and 3)");

    // The word the console's audio processor writes when a command is done lives on the APU heap, at an address the title passes.
    void* word = nullptr;
    auto* apu = make<uint32_t>();
    check(gcall<HRESULT>(create_heap, uint32_t(1u << 20), uint32_t(0)) == S_OK, "ApuCreateHeap");
    check(gcall<HRESULT>(alloc, &word, apu, uint32_t(64), uint32_t(16), uint32_t(1)) == S_OK && word && *apu, "ApuAlloc gives an address and its APU address (a fifth argument on the stack)");
    check(gcall<void*>(map_apu, *apu) == word, "ApuMapApuAddress leads back to it");

    auto* config = make<AcpMessage>()->data;
    config[0] = 0x02 | 0x10 | 0x80;  // flowgraph completed, command completed, disconnected
    check(vcall<HRESULT>(hal, 2, uint32_t(2), uint64_t(0), uint32_t(0), static_cast<const void*>(config), uint32_t(0)) == S_OK, "SubmitCommand (slot 2): the message kinds the title wants");
    config[0] = 5;
    config[1] = 77;
    const uint64_t id = 0x1122334455667788ull;
    check(vcall<HRESULT>(hal, 2, uint32_t(1), id, uint32_t(3), static_cast<const void*>(config), *apu) == S_OK, "SubmitCommand: load a flowgraph, with an id and a notification address");
    check(word && *static_cast<const uint32_t*>(word) == 1, "the notification word at that APU address is written");
    check(vcall<uint32_t>(hal, 4) == 2, "two messages wait");
    check(vcall<uint32_t>(hal, 3, static_cast<void*>(message)) == 1 && message->kind == 0x02 && message->data[0] == 77, "PopMessage (slot 3): the flowgraph is loaded");
    check(vcall<uint32_t>(hal, 3, static_cast<void*>(message)) == 1 && message->kind == 0x10 && message->data[0] == 1 && std::memcmp(&message->data[1], &id, 8) == 0,
          "and the command completed, with its number and the 64-bit id");

    auto* contexts = make<ShapeContexts>();
    const uint32_t counts[6] = {8, 2, 8, 2, 4, 2};
    std::memcpy(contexts->counts, counts, sizeof counts);
    bool all = gcall<HRESULT>(alloc_contexts, static_cast<void*>(contexts)) == S_OK;
    for (int i = 0; i < 6; ++i) all = all && contexts->counts[i] == counts[i] && contexts->arrays[i] && contexts->apu[i];
    check(all, "AcpHalAllocateShapeContexts fills the six arrays and their APU addresses");
    check(gcall<HRESULT>(release_contexts, hal) == S_OK, "AcpHalReleaseShapeContexts");

    check(vcall<HRESULT>(hal, 1) == S_OK, "Disconnect (slot 1)");
    check(vcall<uint32_t>(hal, 3, static_cast<void*>(message)) == 1 && message->kind == 0x80, "tells the title so in a message");
    check(vcall<HRESULT>(hal, 5) == S_OK, "Release (slot 5)");
    gcall<void>(apu_free, word);
}

// ---- 7. sound: the endpoint behind CoCreateInstance ----------------------------------------------------------------------------------

struct Kernel {
    gta6rt_gva create_event = 0, wait = 0, close = 0;
};
Kernel kernel_exports() {
    return {guest_export("kernel32.dll", "CreateEventW"), guest_export("kernel32.dll", "WaitForSingleObject"), guest_export("kernel32.dll", "CloseHandle")};
}
void* make_event(const Kernel& k) {
    return gcall<void*>(k.create_event, static_cast<void*>(nullptr), int32_t(0), int32_t(0), static_cast<void*>(nullptr));
}

// An event-driven shared stream, driven as a title's audio thread drives one, and its four services.
void check_audio_client(void* device, const Kernel& k) {
    void* client = nullptr;
    check(vcall<HRESULT>(device, 3, &__uuidof(IAudioClient), uint32_t(CLSCTX_ALL), static_cast<void*>(nullptr), &client) == S_OK && client,
          "IMMDevice::Activate (slot 3) makes an IAudioClient");
    void* event = make_event(k);
    if (!client || !event) return;
    void* newer = nullptr;
    check(vcall<HRESULT>(client, kQueryInterface, &__uuidof(IAudioClient3), &newer) == S_OK && newer == client, "it is an IAudioClient3 too, at the same address");
    if (newer) vcall<ULONG>(newer, kRelease);

    WAVEFORMATEX* mix = nullptr;
    check(vcall<HRESULT>(client, 8, &mix) == S_OK && mix && mix->nChannels == 8 && mix->nSamplesPerSec == 48000 && mix->nBlockAlign == 32,
          "GetMixFormat (slot 8): 7.1 at 48 kHz");
    if (!mix) return;
    WAVEFORMATEX* closest = reinterpret_cast<WAVEFORMATEX*>(1);
    check(vcall<HRESULT>(client, 7, int32_t(0), static_cast<const void*>(mix), &closest) == S_OK && !closest, "IsFormatSupported (slot 7) takes it");
    auto* period = make<int64_t>();
    auto* minimum = make<int64_t>();
    check(vcall<HRESULT>(client, 9, period, minimum) == S_OK && *period == 100000 && *minimum == 30000, "GetDevicePeriod (slot 9): 10 ms, 3 ms at least");
    void* early = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(client, 14, &__uuidof(IAudioRenderClient), &early) == AUDCLNT_E_NOT_INITIALIZED && !early,
          "GetService (slot 14) before Initialize is refused and clears the out pointer");
    check(vcall<HRESULT>(client, 3, int32_t(0), uint32_t(AUDCLNT_STREAMFLAGS_EVENTCALLBACK), int64_t(200000), int64_t(0), static_cast<const void*>(mix),
                         static_cast<void*>(nullptr)) == S_OK,
          "Initialize (slot 3): three of its seven arguments are on the stack");
    auto* frames = make<uint32_t>();
    check(vcall<HRESULT>(client, 4, frames) == S_OK && *frames == 960, "GetBufferSize (slot 4): the 20 ms asked for");
    check(vcall<HRESULT>(client, 13, event) == S_OK, "SetEventHandle (slot 13)");

    void *render = nullptr, *clock = nullptr, *volume = nullptr, *channels = nullptr;
    check(vcall<HRESULT>(client, 14, &__uuidof(IAudioRenderClient), &render) == S_OK && render && vcall<HRESULT>(client, 14, &__uuidof(IAudioClock), &clock) == S_OK && clock &&
              vcall<HRESULT>(client, 14, &__uuidof(ISimpleAudioVolume), &volume) == S_OK && volume &&
              vcall<HRESULT>(client, 14, &__uuidof(IAudioStreamVolume), &channels) == S_OK && channels,
          "GetService hands out the render client, the clock and the two volumes");
    void* none = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(client, 14, &__uuidof(IMMDevice), &none) == E_NOINTERFACE && !none, "and refuses what is not a service");
    if (!render || !clock || !volume || !channels) return;

    check(vcall<HRESULT>(client, 10) == S_OK, "Start (slot 10)");
    uint64_t rendered = 0;
    bool ok = true;
    for (int pass = 0; pass < 20 && ok; ++pass) {
        auto* padding = make<uint32_t>();
        unsigned char* data = nullptr;
        ok = gcall<uint32_t>(k.wait, event, uint32_t(2000)) == 0 && vcall<HRESULT>(client, 6, padding) == S_OK && *padding <= *frames;
        const uint32_t room = *frames - *padding;
        ok = ok && vcall<HRESULT>(render, 3, room, &data) == S_OK && (data || !room);
        if (ok && room) std::memset(data, 0, size_t(room) * mix->nBlockAlign);
        ok = ok && vcall<HRESULT>(render, 4, room, uint32_t(0)) == S_OK;
        rendered += room;
    }
    check(ok && rendered > *frames, "twenty passes of a render loop: the event wakes the title, the free part of the buffer is filled and given back");
    auto* position = make<uint64_t>();
    auto* when = make<uint64_t>();
    auto* frequency = make<uint64_t>();
    check(vcall<HRESULT>(clock, 3, frequency) == S_OK && *frequency == 48000 && vcall<HRESULT>(clock, 4, position, when) == S_OK && *position > 0 && *position <= rendered && *when,
          "the clock's position (slot 4) moved with the frames, at 48000 a second (slot 3)");

    auto* level = make<float>();
    check(vcall<HRESULT>(volume, 3, 0.25f, static_cast<void*>(nullptr)) == S_OK && vcall<HRESULT>(volume, 4, level) == S_OK && *level == 0.25f,
          "SetMasterVolume (slot 3) takes its level in xmm1");
    check(vcall<HRESULT>(volume, 3, 1.5f, static_cast<void*>(nullptr)) == E_INVALIDARG, "and refuses one above 1");
    auto* mute = make<int32_t>();
    check(vcall<HRESULT>(volume, 5, int32_t(1), static_cast<void*>(nullptr)) == S_OK && vcall<HRESULT>(volume, 6, mute) == S_OK && *mute == 1, "SetMute and GetMute (slots 5 and 6)");
    auto* count = make<uint32_t>();
    *level = 0;
    check(vcall<HRESULT>(channels, 3, count) == S_OK && *count == 8 && vcall<HRESULT>(channels, 4, uint32_t(3), 0.5f) == S_OK &&
              vcall<HRESULT>(channels, 5, uint32_t(3), level) == S_OK && *level == 0.5f,
          "SetChannelVolume (slot 4) takes the channel in edx and the level in xmm2");
    float* all = reinterpret_cast<float*>(make<Bytes>());
    for (int i = 0; i < 8; ++i) all[i] = static_cast<float>(i) / 8;
    check(vcall<HRESULT>(channels, 6, uint32_t(8), static_cast<const float*>(all)) == S_OK && vcall<HRESULT>(channels, 7, uint32_t(8), all + 8) == S_OK && std::memcmp(all, all + 8, 32) == 0,
          "SetAllVolumes and GetAllVolumes (slots 6 and 7)");

    check(vcall<HRESULT>(client, 11) == S_OK && vcall<HRESULT>(client, 12) == S_OK, "Stop and Reset (slots 11 and 12)");
    bool gone = true;
    for (void* service : {render, clock, volume, channels}) gone = vcall<ULONG>(service, kRelease) == 0 && gone;
    check(gone && vcall<ULONG>(client, kRelease) == 0, "the services go, then the client: its count was held by each of them");
    gcall<void>(guest_export("ole32.dll", "CoTaskMemFree"), static_cast<void*>(mix));
    gcall<int32_t>(k.close, event);
}

// What the title plays through: a spatial stream with a bed of static objects.
void check_spatial_audio(void* device, const Kernel& k) {
    void* spatial = nullptr;
    check(vcall<HRESULT>(device, 3, &__uuidof(ISpatialAudioClient), uint32_t(CLSCTX_ALL), static_cast<void*>(nullptr), &spatial) == S_OK && spatial,
          "IMMDevice::Activate makes an ISpatialAudioClient");
    void* event = make_event(k);
    if (!spatial || !event) return;
    auto* mask = make<uint32_t>();
    check(vcall<HRESULT>(spatial, 4, mask) == S_OK && *mask == 0x1FE, "GetNativeStaticObjectTypeMask (slot 4): the eight of a 7.1 bed");
    float* at = reinterpret_cast<float*>(make<Bytes>());
    check(vcall<HRESULT>(spatial, 3, uint32_t(AudioObjectType_SideRight), at, at + 1, at + 2) == S_OK && at[0] == 1.0f && at[1] == 0.0f && at[2] == 0.0f,
          "GetStaticObjectPosition (slot 3) writes three floats, the last through the stack");
    void* formats = nullptr;
    WAVEFORMATEX* format = nullptr;
    auto* count = make<uint32_t>();
    check(vcall<HRESULT>(spatial, 6, &formats) == S_OK && formats && vcall<HRESULT>(formats, 3, count) == S_OK && *count == 1 &&
              vcall<HRESULT>(formats, 4, uint32_t(0), &format) == S_OK && format && format->nChannels == 1 && format->nSamplesPerSec == 48000,
          "the format enumerator (slot 6) lists one format: mono at 48 kHz");
    if (!format) return;
    check(vcall<HRESULT>(spatial, 7, static_cast<const void*>(format), count) == S_OK && *count == 480 && vcall<HRESULT>(spatial, 8, static_cast<const void*>(format)) == S_OK &&
              vcall<HRESULT>(spatial, 9, &__uuidof(ISpatialAudioObjectRenderStream), static_cast<const void*>(nullptr)) == S_OK,
          "the questions about it (slots 7 to 9)");

    auto* params = make<SpatialAudioObjectRenderStreamActivationParams>();
    params->ObjectFormat = format;
    params->StaticObjectTypeMask = static_cast<AudioObjectType>(AudioObjectType_FrontLeft | AudioObjectType_FrontRight);
    params->EventHandle = event;
    auto* blob = make<PROPVARIANT>();
    blob->vt = VT_BLOB;
    blob->blob.cbSize = sizeof *params;
    blob->blob.pBlobData = reinterpret_cast<BYTE*>(params);
    void* stream = nullptr;
    check(vcall<HRESULT>(spatial, 10, static_cast<const void*>(blob), &__uuidof(ISpatialAudioObjectRenderStream), &stream) == S_OK && stream,
          "ActivateSpatialAudioStream (slot 10) with the title's parameters");
    if (!stream) return;
    void* left = nullptr;
    check(vcall<HRESULT>(stream, 10, uint32_t(AudioObjectType_FrontLeft), &left) == S_OK && left, "ActivateSpatialAudioObject (slot 10): front left");
    void* twice = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(stream, 10, uint32_t(AudioObjectType_FrontLeft), &twice) == SPTLAUDCLNT_E_OBJECT_ALREADY_ACTIVE && !twice, "a second one is refused and clears the out pointer");
    if (!left) return;
    auto* kind = make<uint32_t>();
    auto* active = make<int32_t>();
    check(vcall<HRESULT>(left, 6, kind) == S_OK && *kind == AudioObjectType_FrontLeft && vcall<HRESULT>(left, 5, active) == S_OK && *active == 1, "it says what it is and that it is active (slots 6 and 5)");

    check(vcall<HRESULT>(stream, 5) == S_OK, "Start (slot 5)");
    bool ok = true;
    for (int pass = 0; pass < 10 && ok; ++pass) {
        auto* dynamic = make<uint32_t>();
        auto* frames = make<uint32_t>();
        auto* length = make<uint32_t>();
        unsigned char* data = nullptr;
        ok = gcall<uint32_t>(k.wait, event, uint32_t(2000)) == 0 && vcall<HRESULT>(stream, 8, dynamic, frames) == S_OK && *frames == 480;
        ok = ok && vcall<HRESULT>(left, 3, &data, length) == S_OK && data && *length == 1920;
        if (ok) std::memset(data, 0, *length);
        ok = ok && vcall<HRESULT>(left, 7, 1.0f, -2.0f, 3.0f) == S_OK && vcall<HRESULT>(left, 8, 0.5f) == S_OK;
        if (pass == 9) ok = ok && vcall<HRESULT>(left, 4, uint32_t(480)) == S_OK;  // SetEndOfStream
        ok = ok && vcall<HRESULT>(stream, 9) == S_OK;
    }
    check(ok, "ten passes: the event, BeginUpdating (8), the object's 1920-byte buffer (3), position (7) and volume (8), EndUpdating (9)");
    check(vcall<HRESULT>(left, 5, active) == S_OK && *active == 0, "after SetEndOfStream (slot 4) the object is no longer active");
    check(vcall<HRESULT>(left, 8, 2.0f) == E_INVALIDARG, "SetVolume (slot 8) refuses a level above 1");
    check(vcall<HRESULT>(stream, 6) == S_OK && vcall<HRESULT>(stream, 7) == S_OK, "Stop and Reset (slots 6 and 7)");
    check(vcall<ULONG>(left, kRelease) == 0 && vcall<ULONG>(stream, kRelease) == 0 && vcall<ULONG>(formats, kRelease) == 0 && vcall<ULONG>(spatial, kRelease) == 0,
          "the object, the stream, the enumerator and the client are released");
    gcall<int32_t>(k.close, event);
}

void check_audio() {
    const gta6rt_gva create = guest_export("api-ms-win-core-com-l1-1-0.dll", "CoCreateInstance");
    const gta6rt_gva task_free = guest_export("api-ms-win-core-com-l1-1-0.dll", "CoTaskMemFree");
    const gta6rt_gva variant_clear = guest_export("api-ms-win-core-com-l1-1-0.dll", "PropVariantClear");
    const Kernel k = kernel_exports();
    const bool served = create && task_free && variant_clear && k.create_event && k.wait && k.close;
    check(served, "CoCreateInstance and what a sound thread needs are served as exports");
    if (!served) return;
    const GUID* clsid = &rt::silent_audio::kClsidMMDeviceEnumerator;
    void* enumerator = nullptr;
    check(gcall<HRESULT>(create, clsid, static_cast<void*>(nullptr), uint32_t(CLSCTX_ALL), &__uuidof(IMMDeviceEnumerator), &enumerator) == S_OK && enumerator,
          "CoCreateInstance(MMDeviceEnumerator) from the title");
    void* unserved = reinterpret_cast<void*>(1);
    check(gcall<HRESULT>(create, &kUnknownClass, static_cast<void*>(nullptr), uint32_t(CLSCTX_ALL), &__uuidof(IUnknown), &unserved) == static_cast<HRESULT>(0x80040154) && !unserved,
          "a class nobody registered answers REGDB_E_CLASSNOTREG");
    // Host code that asks the same table keeps getting an object it can call itself.
    using CoCreate = HRESULT(WINAPI*)(const GUID*, void*, uint32_t, const GUID*, void**);
    const auto host_create = reinterpret_cast<CoCreate>(rt::shims::find("ole32.dll", "CoCreateInstance"));
    IMMDeviceEnumerator* host = nullptr;
    IMMDevice* host_device = nullptr;
    check(host_create && host_create(clsid, nullptr, CLSCTX_ALL, &__uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&host)) == S_OK && host &&
              host->GetDefaultAudioEndpoint(eRender, eConsole, &host_device) == S_OK && host_device,
          "a host caller of CoCreateInstance still gets the C++ object");
    if (host_device) host_device->Release();
    if (host) host->Release();
    if (!enumerator) return;

    void* other = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(enumerator, kQueryInterface, &__uuidof(IMMDevice), &other) == E_NOINTERFACE && !other, "QueryInterface of another interface on the enumerator is refused");
    void* device = nullptr;
    check(vcall<HRESULT>(enumerator, 4, int32_t(eRender), int32_t(eConsole), &device) == S_OK && device, "GetDefaultAudioEndpoint (slot 4) gives an output");
    void* collection = nullptr;
    void *first = nullptr, *again = nullptr;
    auto* count = make<uint32_t>();
    check(vcall<HRESULT>(enumerator, 3, int32_t(eRender), uint32_t(DEVICE_STATE_ACTIVE), &collection) == S_OK && collection && vcall<HRESULT>(collection, 3, count) == S_OK && *count == 1,
          "EnumAudioEndpoints (slot 3) lists it");
    if (collection) {
        check(vcall<HRESULT>(collection, 4, uint32_t(0), &first) == S_OK && first && vcall<HRESULT>(collection, 4, uint32_t(0), &again) == S_OK && again == first, "Item (slot 4) answers the same device each time");
        void* past = reinterpret_cast<void*>(1);
        check(vcall<HRESULT>(collection, 4, uint32_t(1), &past) == E_INVALIDARG && !past, "and refuses an index past the end");
        for (void* p : {first, again, collection})
            if (p) vcall<ULONG>(p, kRelease);
    }
    if (!device) return;

    char16_t* id = nullptr;
    void* by_id = nullptr;
    check(vcall<HRESULT>(device, 5, &id) == S_OK && id && vcall<HRESULT>(enumerator, 5, static_cast<const char16_t*>(id), &by_id) == S_OK && by_id, "the device's id (slot 5) finds it again (enumerator slot 5)");
    gcall<void>(task_free, static_cast<void*>(id));
    if (by_id) vcall<ULONG>(by_id, kRelease);
    auto* state = make<uint32_t>();
    check(vcall<HRESULT>(device, 6, state) == S_OK && *state == DEVICE_STATE_ACTIVE, "GetState (slot 6): active");

    // IMMEndpoint is a second interface of the device, at an address of its own.
    void* endpoint = nullptr;
    void* back = nullptr;
    auto* flow = make<int32_t>();
    *flow = 7;
    check(vcall<HRESULT>(device, kQueryInterface, &__uuidof(IMMEndpoint), &endpoint) == S_OK && endpoint && endpoint != device && vcall<HRESULT>(endpoint, 3, flow) == S_OK && *flow == eRender,
          "QueryInterface to IMMEndpoint, whose GetDataFlow (slot 3) says render");
    if (endpoint) {
        check(vcall<HRESULT>(endpoint, kQueryInterface, &__uuidof(IMMDevice), &back) == S_OK && back == device, "and back to the device it came from");
        if (back) vcall<ULONG>(back, kRelease);
        vcall<ULONG>(endpoint, kRelease);
    }

    void* store = nullptr;
    check(vcall<HRESULT>(device, 4, uint32_t(STGM_READ), &store) == S_OK && store, "OpenPropertyStore (slot 4)");
    if (store) {
        static const PROPERTYKEY kFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
        auto* value = make<PROPVARIANT>();
        auto* key = make<PROPERTYKEY>();
        check(vcall<HRESULT>(store, 3, count) == S_OK && *count > 0 && vcall<HRESULT>(store, 4, uint32_t(0), key) == S_OK && std::memcmp(key, &kFriendlyName, sizeof kFriendlyName) == 0,
              "GetCount and GetAt (slots 3 and 4)");
        check(vcall<HRESULT>(store, 5, &kFriendlyName, value) == S_OK && value->vt == VT_LPWSTR && value->pwszVal && std::char_traits<char16_t>::length(value->pwszVal) > 0,
              "GetValue (slot 5) of the name gives a string the title owns");
        check(gcall<HRESULT>(variant_clear, value) == S_OK && value->vt == VT_EMPTY, "which PropVariantClear frees");
        check(vcall<ULONG>(store, kRelease) == 0, "the store is released");
    }

    check_audio_client(device, k);
    check_spatial_audio(device, k);
    check(vcall<ULONG>(device, kRelease) == 0 && vcall<ULONG>(enumerator, kRelease) == 0, "the device and the enumerator are released");
}

// ---- 8. GameInput -----------------------------------------------------------------------------------------------------------------

std::atomic<uint64_t> g_rumble_pad{0};
rt::gameinput_mac::RumbleLevels g_rumble;

void check_gameinput() {
    using namespace gi;
    namespace mac = rt::gameinput_mac;
    const gta6rt_gva create = guest_export("gameinput.dll", "#1");  // the executable imports it by ordinal
    const Kernel k = kernel_exports();
    check(create && guest_export("gameinput.dll", "GameInputCreate") && k.wait && k.close, "GameInputCreate is served by name and by ordinal");
    if (!create || !k.wait || !k.close) return;
    void* input = nullptr;
    void* again = nullptr;
    check(gcall<HRESULT>(create, &input) == S_OK && input && gcall<HRESULT>(create, &again) == S_OK && again == input, "GameInputCreate gives the title one IGameInput");
    if (!input) return;
    void* same = nullptr;
    check(vcall<HRESULT>(input, kQueryInterface, &IID_IGameInput, &same) == S_OK && same == input, "QueryInterface of its own id answers it");
    void* refused = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(input, kQueryInterface, &IID_IGameInputDevice, &refused) == E_NOINTERFACE && !refused, "and of a device's id is refused");
    for (void* p : {again, same})
        if (p) vcall<ULONG>(p, kRelease);

    // IGameInput: 3 GetCurrentTimestamp, 4 GetCurrentReading, 5 GetNextReading, 6 GetPreviousReading, 8 RegisterReadingCallback,
    // 9 RegisterDeviceCallback, 13 UnregisterCallback, 14 CreateDispatcher, 15 CreateAggregateDevice, 16 FindDeviceFromId.
    // IGameInputDevice: 3 GetDeviceInfo, 4 GetDeviceStatus, 5 GetBatteryState, 10 SetRumbleState. IGameInputReading: 4 GetSequenceNumber,
    // 5 GetTimestamp, 6 GetDevice, 9 GetControllerAxisState, 11 GetControllerButtonState, 22 GetGamepadState.
    const uint64_t main_teb = current_teb();
    const uint32_t kPad = GameInputKindGamepad;
    constexpr uint32_t kStatus = GameInputDeviceConnected | GameInputDeviceInputEnabled | GameInputDeviceOutputEnabled | GameInputDeviceWireless;
    mac::PadDesc desc;
    desc.key = "gdk-wall-pad";
    desc.name = "Wall test pad";
    desc.vendor = 0x054C;
    desc.product = 0x0CE6;
    desc.rumble_motors = mac::kRumbleLow | mac::kRumbleHigh;
    desc.wireless = true;
    const uint64_t pad = mac::sink().connect(desc);

    auto* plugged = make<DeviceCtx>();
    auto* device_token = make<uint64_t>();
    check(vcall<HRESULT>(input, 9, static_cast<void*>(nullptr), kPad, uint32_t(GameInputDeviceAnyStatus), int32_t(GameInputBlockingEnumeration), static_cast<void*>(plugged),
                         code(kOffDeviceCb), device_token) == S_OK && load(plugged->calls) == 1,
          "RegisterDeviceCallback (slot 9), blocking: the guest callback heard of the pad before the call returned");
    check(plugged->token == *device_token && *device_token && plugged->current == kStatus && plugged->previous == 0 && plugged->teb == main_teb,
          "on the caller's thread, with its token and the status (two arguments on the stack)");
    check(plugged->device && plugged->status == kStatus, "and guest code called the device it was given (GetDeviceStatus, slot 4)");
    void* device = reinterpret_cast<void*>(plugged->device);
    if (!device) return;
    const auto* info = vcall<const GameInputDeviceInfo*>(device, 3);
    check(info && info->infoSize == sizeof(GameInputDeviceInfo) && info->vendorId == 0x054C && info->productId == 0x0CE6 && info->displayName && desc.name == info->displayName->data,
          "GetDeviceInfo (slot 3) describes the pad");
    void* found = nullptr;
    check(info && vcall<HRESULT>(input, 16, static_cast<const void*>(&info->deviceId), &found) == S_OK && found == device, "FindDeviceFromId (slot 16) answers it by the same pointer");
    if (found) vcall<ULONG>(found, kRelease);

    // Readings: one from before a change, one from after, and the way between them.
    const auto same_state = [](const GameInputGamepadState& g, const mac::PadState& p) {
        return g.buttons == p.buttons && g.leftTrigger == p.lt && g.rightTrigger == p.rt && g.leftThumbstickX == p.lx && g.leftThumbstickY == p.ly &&
               g.rightThumbstickX == p.rx && g.rightThumbstickY == p.ry;
    };
    void* before = nullptr;
    check(vcall<HRESULT>(input, 4, kPad, device, &before) == S_OK && before, "GetCurrentReading (slot 4) of that device");
    if (!before) return;
    mac::PadState held;
    held.buttons = mac::btn::A | mac::btn::RightShoulder;
    held.lt = 0.25f;
    held.rt = 1.0f;
    held.lx = -0.5f;
    held.ly = 0.75f;
    held.rx = 0.125f;
    held.ry = -1.0f;
    mac::sink().state(pad, held, false);
    void* after = nullptr;
    check(vcall<HRESULT>(input, 5, before, kPad, device, &after) == S_OK && after && after != before, "GetNextReading (slot 5) from a reading the title holds");
    if (!after) return;
    void* previous = nullptr;
    check(vcall<HRESULT>(input, 6, after, kPad, static_cast<void*>(nullptr), &previous) == S_OK && previous == before, "GetPreviousReading (slot 6) leads back to the same object");
    if (previous) vcall<ULONG>(previous, kRelease);
    auto* state = make<GameInputGamepadState>();
    check(vcall<bool>(after, 22, static_cast<void*>(state)) && same_state(*state, held), "GetGamepadState (slot 22): the buttons, triggers and sticks");
    float* axes = reinterpret_cast<float*>(make<Bytes>());
    check(vcall<uint32_t>(after, 9, uint32_t(6), axes) == 6 && axes[0] == 0.25f && axes[1] == 0.875f && axes[4] == 0.25f && axes[5] == 1.0f, "GetControllerAxisState (slot 9)");
    bool* buttons = reinterpret_cast<bool*>(make<Bytes>());
    check(vcall<uint32_t>(after, 11, uint32_t(15), buttons) == 15 && buttons[0] && !buttons[1], "GetControllerButtonState (slot 11)");
    void* source = nullptr;
    vcall<void>(after, 6, &source);
    check(source == device, "GetDevice (slot 6) of a reading is the device by the same pointer");
    if (source) vcall<ULONG>(source, kRelease);
    check(vcall<uint64_t>(after, 4, kPad) == vcall<uint64_t>(before, 4, kPad) + 1 && vcall<uint64_t>(after, 5) >= vcall<uint64_t>(before, 5) && vcall<uint64_t>(input, 3) >= vcall<uint64_t>(after, 5),
          "sequence numbers and timestamps (slots 4 and 5, IGameInput slot 3) are in order");
    void* none = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(input, 4, kPad, reinterpret_cast<void*>(0x1000), &none) == GAMEINPUT_E_DEVICE_NOT_FOUND && !none, "a pointer that is no device is refused, not read");
    void* aggregate = nullptr;
    void* any = nullptr;
    check(vcall<HRESULT>(input, 15, kPad, &aggregate) == S_OK && aggregate && aggregate != device && vcall<HRESULT>(input, 4, kPad, aggregate, &any) == S_OK && any == after,
          "the aggregate gamepad (slot 15) answers with the pad's current reading");
    for (void* p : {aggregate, any})
        if (p) vcall<ULONG>(p, kRelease);

    // A reading callback with a threshold of 0.5, which is the fourth argument: xmm3.
    auto* heard = make<ReadingCtx>();
    auto* reading_token = make<uint64_t>();
    check(vcall<HRESULT>(input, 8, device, kPad, 0.5f, static_cast<void*>(heard), code(kOffReadingCb), reading_token) == S_OK && *reading_token, "RegisterReadingCallback (slot 8)");
    mac::PadState nudged = held;
    nudged.lx = -0.25f;
    mac::sink().state(pad, nudged, false);
    mac::PadState moved = nudged;
    moved.lx = 0.75f;
    mac::sink().state(pad, moved, false);
    check(wait_for([&] { return load(heard->calls) >= 1; }), "a change past the threshold reaches the guest callback");
    check(load(heard->calls) == 1 && same_state(heard->state, moved) && heard->answered == 1, "the smaller one before it did not, and guest code read the pad through the reading it was given");
    check(heard->token == *reading_token && !heard->overrun && heard->teb && heard->teb != main_teb, "on a thread of the runtime's with a TEB of its own");
    void* kept = reinterpret_cast<void*>(heard->reading);
    void* now = nullptr;
    check(heard->refs >= 2 && vcall<HRESULT>(input, 4, kPad, device, &now) == S_OK && now == kept, "the reading guest code kept with AddRef is the current one");
    for (void* p : {kept, now})
        if (p) vcall<ULONG>(p, kRelease);

    // A dispatcher: the title's own thread runs the callbacks, when it asks.
    void* dispatcher = nullptr;
    void* woken = nullptr;
    check(vcall<HRESULT>(input, 14, &dispatcher) == S_OK && dispatcher && vcall<HRESULT>(dispatcher, 4, &woken) == S_OK && woken, "CreateDispatcher (slot 14) and its wait handle (slot 4)");
    if (dispatcher && woken) {
        mac::PadState pressed = moved;
        pressed.buttons = mac::btn::B;
        mac::sink().state(pad, pressed, false);
        check(gcall<uint32_t>(k.wait, woken, uint32_t(5000)) == 0 && load(heard->calls) == 1, "a new reading wakes the title's wait, and no callback runs yet");
        check(vcall<bool>(dispatcher, 3, uint64_t(1000)) == false && load(heard->calls) == 2, "Dispatch (slot 3) runs it and answers that nothing is left");
        check(heard->teb == main_teb && same_state(heard->state, pressed), "on the thread that dispatched, with the new state");
        if (load(heard->calls) == 2) vcall<ULONG>(reinterpret_cast<void*>(heard->reading), kRelease);
        gcall<int32_t>(k.close, woken);
        check(vcall<ULONG>(dispatcher, kRelease) == 0, "the dispatcher is released");
    }
    check(vcall<bool>(input, 13, *reading_token, uint64_t(1000)) && !vcall<bool>(input, 13, *reading_token, uint64_t(1000)), "UnregisterCallback (slot 13) finds it once");

    mac::set_rumble_observer([](uint64_t handle, const mac::RumbleLevels& levels) {
        g_rumble = levels;
        g_rumble_pad = handle;
    });
    auto* rumble = make<GameInputRumbleParams>();
    *rumble = {0.5f, 0.25f, 0.0f, 1.0f};
    vcall<void>(device, 10, static_cast<const void*>(rumble));
    mac::set_rumble_observer(nullptr);
    check(g_rumble_pad == pad && g_rumble.low == 0.5f && g_rumble.high == 0.25f && g_rumble.right_trigger == 1.0f, "SetRumbleState (slot 10) reaches the pad's motors");
    auto* battery = make<GameInputBatteryState>();
    battery->status = GameInputBatteryCharging;
    vcall<void>(device, 5, static_cast<void*>(battery));
    check(battery->status == GameInputBatteryUnknown, "GetBatteryState (slot 5) writes the title's structure");

    mac::sink().disconnect(pad);
    check(wait_for([&] { return load(plugged->calls) == 2; }) && plugged->device == reinterpret_cast<uint64_t>(device) && plugged->current == 0 && plugged->previous == kStatus && plugged->status == 0,
          "unplugging the pad reaches the device callback, by the same pointer");
    none = reinterpret_cast<void*>(1);
    check(vcall<HRESULT>(input, 4, kPad, device, &none) == GAMEINPUT_E_DEVICE_DISCONNECTED && !none, "and its readings are gone");
    vcall<bool>(input, 13, *device_token, uint64_t(1000));
    check(vcall<ULONG>(before, kRelease) == 0 && vcall<ULONG>(after, kRelease) == 0, "the title's last references free the two readings");
}

}  // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    ::setenv("GTA6RT_INPUT", "test", 1);  // no controller framework: the pad of this test
    ::setenv("GTA6RT_AUDIO", "off", 1);   // the streams run on their own clock, no output is opened
    gta6rt_isa_config cfg{};
    check(gta6rt_isa_init(&cfg) == GTA6RT_OK, "isa_init");
    check(gta6rt_shims_init() == GTA6RT_OK, "shims_init");
    check(gta6rt_shims_gdk_register() == GTA6RT_OK, "gdk_register");
    check(map_memory(), "guest code and data memory is mapped and the code registered");

    const char* tmp = std::getenv("TMPDIR");
    std::string root = std::string(tmp && *tmp ? tmp : "/tmp");
    while (root.size() > 1 && root.back() == '/') root.pop_back();
    root += "/gdk_wall_XXXXXX";
    std::vector<char> templ(root.begin(), root.end());
    templ.push_back('\0');
    if (!mkdtemp(templ.data())) {
        check(false, "a scratch folder is made");
        std::printf("gdk_xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
        return 1;
    }
    root = templ.data();
    g_game = root + "/game";
    check(::mkdir(g_game.c_str(), 0755) == 0 && ::mkdir((g_game + "/data").c_str(), 0755) == 0 && ::mkdir((root + "/overlay").c_str(), 0755) == 0,
          "the scratch GAME: and overlay folders are made");
    check(gta6rt_shims_configure_paths(g_game.c_str(), (root + "/overlay").c_str()) == GTA6RT_OK, "configure_paths");

    check_registration();
    const Runtime runtime = check_loader();
    const Objects objects = check_runtime_objects(runtime);
    check_acphal();
    check_audio();
    check_gpu_window();
    check_dstorage();
    check_gpu_window_released();
    check_task_queue_and_async(objects);
    check_gameinput();
    if (runtime.uninit) check(gcall<HRESULT>(runtime.uninit) == S_OK, "UninitializeApiImpl answers S_OK to a guest call");

    remove_tree(root);
    std::printf("gdk_xs_wall_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}

#endif
