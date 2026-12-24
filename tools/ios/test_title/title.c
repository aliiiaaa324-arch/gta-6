// A small x86-64 Windows program that takes the game's path through the engine, to find out whether a run works from Play to picture
// before any game file is involved. It is our own code and holds no game data. build.py compiles it into package/.
//
// It does what the retail title does, with the console's calls (vtable slots of the Xbox D3D12, docs in d3d12_vulkan/shims): a window
// through user32, D3D12XboxCreateDevice, resources through device slot 127, the console's frame loop (device slots 78 to 80), barriers
// through list slot 146, a pipeline through slot 57 (the native description) and one through slot 10, textures read through descriptor
// tables, buffers placed on its own memory (device slot 133), a compute pass, and PresentX with a frame token.
//
// Command line, all optional: "scene=clear|draw|native|texture|memory|compute|all" (all), "frames=N" (0: until the window closes). The
// exit code is 0, or the number of the step that failed (enum Step); the last step is also in the log.
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int i32;
typedef float f32;

#define IMPORT __declspec(dllimport)
IMPORT void ExitProcess(u32);
IMPORT void OutputDebugStringA(const char*);
IMPORT const char* GetCommandLineA(void);
IMPORT u64 GetTickCount64(void);
IMPORT void* CreateEventA(void*, i32, i32, const char*);
IMPORT u32 WaitForSingleObject(void*, u32);

typedef struct { u32 size, style; void* proc; i32 cls_extra, wnd_extra; void *instance, *icon, *cursor, *brush; const char *menu, *name; void* small; } WndClass;
typedef struct { void* window; u32 message; u64 wparam, lparam; u32 time; i32 x, y; u32 pad; } Msg;
IMPORT u16 RegisterClassExA(const WndClass*);
IMPORT void* CreateWindowExA(u32, const char*, const char*, u32, i32, i32, i32, i32, void*, void*, void*, void*);
IMPORT i32 ShowWindow(void*, i32);
IMPORT i32 PeekMessageA(Msg*, void*, u32, u32, u32);
IMPORT i32 TranslateMessage(const Msg*);
IMPORT u64 DispatchMessageA(const Msg*);
IMPORT u64 DefWindowProcA(void*, u32, u64, u64);

typedef struct { u32 a; u16 b, c; u8 d[8]; } Guid;
IMPORT i32 D3D12XboxCreateDevice(void*, const void*, const Guid*, void**);
IMPORT i32 D3D12ConfigureVirtualMemoryX(void*);
IMPORT i32 D3D12SerializeRootSignature(const void*, u32, void**, void**);

IMPORT i32 XMemAllocatePhysicalPages(u64, u64* count, u64* pages);
IMPORT void* XMemMapPhysicalPages(void* window, u64 count, const u64* pages);
IMPORT void* XMemVirtualAlloc(void*, u64 bytes, u32 type, u64 attributes, u32 protect);

static const Guid kDevice = {0x189819f1, 0x1db6, 0x4b57, {0xbe, 0x54, 0x18, 0x21, 0x33, 0x9b, 0x85, 0xf7}};
static const Guid kQueue = {0x0ec870a6, 0x5d7e, 0x4c22, {0x8c, 0xfc, 0x5b, 0xaa, 0xe0, 0x76, 0x16, 0xed}};
static const Guid kAllocator = {0x6102dee4, 0xaf59, 0x4b09, {0xb9, 0x99, 0xb4, 0x4d, 0x73, 0xf0, 0x9b, 0x24}};
static const Guid kList = {0x5b160d0f, 0xac1b, 0x4185, {0x8b, 0xa8, 0xb3, 0xae, 0x42, 0xa5, 0xa4, 0x55}};
static const Guid kHeap = {0x8efb471d, 0x616c, 0x4f49, {0x90, 0xf7, 0x12, 0x7b, 0xb7, 0x63, 0xfa, 0x51}};
static const Guid kRoot = {0xc54a6b66, 0x72df, 0x4ee8, {0x8b, 0xe5, 0xa9, 0x46, 0xa1, 0x42, 0x92, 0x14}};
static const Guid kPipeline = {0x765a30f3, 0xf624, 0x4c6f, {0xa8, 0x28, 0xac, 0xe9, 0x48, 0x62, 0x24, 0x45}};
static const Guid kResource = {0x696442be, 0xa72e, 0x4059, {0xbc, 0x79, 0x5b, 0x5c, 0x98, 0x04, 0x0f, 0xad}};
static const Guid kFence = {0x0a753dcf, 0xc4d8, 0x4b91, {0xad, 0xf6, 0xbe, 0x5a, 0x60, 0xd9, 0x5a, 0x76}};

// A method of a COM object by its vtable slot. The console's list keeps the PC order up to slot 26, then runs four slots later.
#define CALL(ret, object, slot, ...) (((ret(*)(void*, __VA_ARGS__))(*(void***)(object))[slot]))
#define CALL0(ret, object, slot) (((ret(*)(void*))(*(void***)(object))[slot])(object))
enum {
    kBlobPointer = 3, kBlobSize = 4, kResourceMap = 8, kHeapCpuStart = 9, kHeapGpuStart = 10, kAllocatorReset = 8,
    kFenceValue = 8, kFenceEvent = 9, kQueueExecute = 10, kQueueSignal = 16, kQueuePresent = 32,
    kDevQueue = 8, kDevAllocator = 9, kDevPipeline = 10, kDevList = 12, kDevHeap = 14, kDevIncrement = 15, kDevRoot = 16, kDevSrv = 18,
    kDevUav = 19, kDevRtv = 20, kDevCommitted = 27, kDevFence = 36, kDevNative = 57, kDevCompute = 62, kDevInterval = 78,
    kDevSchedule = 79, kDevWaitFrame = 80, kDevCommittedX = 127, kDevPlacedX = 133,
    kListClose = 9, kListDraw = 12, kListDispatch = 14, kListCopyTexture = 16, kListTopology = 20, kListViewports = 21, kListScissors = 22,
    kListPipeline = 25, kListHeaps = 32, kListComputeRoot = 33, kListRoot = 34, kListComputeTable = 35, kListTable = 36,
    kListComputeConstants = 39, kListConstants = 40, kListTargets = 50, kListClear = 52, kListReset = 139, kListBarrier = 146,
};

typedef struct { u32 type, cpu_page, pool, node, visible; } HeapProperties;
typedef struct { u32 dimension; u64 alignment, width; u32 height; u16 depth, mips; u32 format, samples, quality, layout, flags; } ResourceDesc;
typedef struct { ResourceDesc base; u32 mip_region[3]; } ResourceDesc1;
typedef struct { u32 format; f32 colour[4]; } ClearValue;
typedef struct { u32 sync_before, sync_after, access_before, access_after, layout_before, layout_after; void* resource; u32 range[6], flags; } TextureBarrier;
typedef struct { u32 type, count; const void* barriers; } BarrierGroup;
typedef struct { void* resource; u32 type; union { struct { u64 offset; u32 format, width, height, depth, pitch; } footprint; u32 index; } u; } CopyLocation;
typedef struct { u32 format, dimension, mapping, pad; union { struct { u32 mip, mips, plane; f32 clamp; } t; u64 size[3]; } u; } SrvDesc;
typedef struct { u32 format, dimension; union { struct { u32 mip, plane; } t; u64 size[4]; } u; } UavDesc;
typedef struct { u32 type, count, base, space, offset; } Range;
typedef struct { u32 type; union { struct { u32 count; const Range* ranges; } table; struct { u32 reg, space, count; } constants; } u; u32 visibility; } RootParameter;
typedef struct { u32 parameter_count; const RootParameter* parameters; u32 sampler_count; const void* samplers; u32 flags; } RootDesc;
typedef struct { const void* code; u64 size; } Bytecode;
typedef struct { u32 enable, logic, src, dst, op, src_alpha, dst_alpha, op_alpha, logic_op; u8 mask; } TargetBlend;
typedef struct {
    void* root;
    Bytecode vs, ps, ds, hs, gs;
    struct { const void* entries; u32 count; const u32* strides; u32 stride_count, stream; } output;
    struct { u32 alpha_to_coverage, independent; TargetBlend target[8]; } blend;
    u32 sample_mask;
    struct { u32 fill, cull, front_ccw; i32 bias; f32 bias_clamp, slope_bias; u32 depth_clip, multisample, line_aa, forced, conservative; } raster;
    struct { u32 enable, write, func, stencil; u8 read_mask, write_mask; u32 front[4], back[4]; } depth;
    struct { const void* elements; u32 count; } input;
    u32 strip_cut, topology, target_count, target_format[8], depth_format, samples, quality, node;
    Bytecode cached;
    u32 flags;
} PipelineDesc;
typedef struct { void* root; Bytecode cs; u32 node; Bytecode cached; u32 flags; } ComputeDesc;
// Device slot 57 (d3d12_vulkan/src/native_pso.h): state blobs A and B, then a {code, records} pair for each of seven stages.
typedef struct { void* root; Bytecode state_a, state_b; struct { Bytecode code, records; } stage[7]; } NativeDesc;
typedef struct { u64 token; u32 count; void* const* resources; const i32* source; const f32* place; u32 colour_space, filter, extended_count; const void* extended; u32 flags; } Plane;

enum Step {
    kStepWindow = 1, kStepMemory, kStepDevice, kStepQueue, kStepFence, kStepList, kStepTargets, kStepRoot, kStepPipeline, kStepNative,
    kStepTexture, kStepCompute, kStepInterval, kStepFrame, kStepPresent, kStepWait,
};
enum { kWidth = 1280, kHeight = 720, kTextW = 256, kTextH = 64, kPitch = 1024, kFrames = 2, kRgba8 = 28 };
enum { kClear = 0, kDraw = 1, kNative = 2, kTexture = 4, kCompute = 8, kMemory = 16, kAll = 31 };
enum { kSrvText = 0, kSrvWaves = 1, kUavWaves = 2 };

int _fltused = 0;
void* memset(void* to, int value, u64 n) { u8* p = to; while (n--) *p++ = (u8)value; return to; }
void* memcpy(void* to, const void* from, u64 n) { u8* p = to; const u8* q = from; while (n--) *p++ = *q++; return to; }

static char* put(char* to, const char* text) { while (*text) *to++ = *text++; *to = 0; return to; }
static char* put_number(char* to, u64 value, u32 base, u32 width) {
    char digits[24];
    u32 n = 0;
    do { digits[n++] = "0123456789ABCDEF"[value % base]; value /= base; } while (value);
    while (n < width) digits[n++] = '0';
    while (n) *to++ = digits[--n];
    *to = 0;
    return to;
}
static void say(const char* text, u64 value, u32 base) {
    char line[160];
    char* p = put(put(line, "test title: "), text);
    if (base) put_number(p, value, base, 1);
    OutputDebugStringA(line);
}
static void need(int ok, enum Step step, const char* what, i32 result) {
    if (ok) return;
    char line[160];
    char* p = put_number(put(line, "test title: FAILED at step "), step, 10, 1);
    p = put(put(put(p, ": "), what), " (0x");
    put(put_number(p, (u32)result, 16, 8), ")");
    OutputDebugStringA(line);
    ExitProcess(step);
}

// "key=value" anywhere in the command line: a pointer to the value, or null.
static const char* option(const char* line, const char* key) {
    for (; line && *line; ++line) {
        u32 n = 0;
        while (key[n] && line[n] == key[n]) ++n;
        if (!key[n]) return line + n;
    }
    return 0;
}
static int is(const char* value, const char* word) {
    if (!value) return 0;
    while (*word && *value == *word) ++value, ++word;
    return !*word;
}

// ---- the shaders: programs in the console's instruction set (rdna2/), or the digests of their containers in shaders.rpf
#include "programs.inc"  // written by build.py

// ---- text: five columns a letter, the lowest bit on top
static const char kLetters[] = " -./0123456789:ABCDEFGHIJKLMNOPQRSTUVWXYZ";
static const u8 kFont[][5] = {
    {0, 0, 0, 0, 0}, {8, 8, 8, 8, 8}, {0, 0x60, 0x60, 0, 0}, {0x20, 0x10, 8, 4, 2}, {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0, 0x42, 0x7F, 0x40, 0},
    {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39},
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, {1, 0x71, 9, 5, 3}, {0x36, 0x49, 0x49, 0x49, 0x36}, {6, 0x49, 0x49, 0x29, 0x1E}, {0, 0x36, 0x36, 0, 0},
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x22, 0x1C},
    {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 9, 9, 9, 1}, {0x3E, 0x41, 0x49, 0x49, 0x7A}, {0x7F, 8, 8, 8, 0x7F}, {0, 0x41, 0x7F, 0x41, 0},
    {0x20, 0x40, 0x41, 0x3F, 1}, {0x7F, 8, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 2, 0xC, 2, 0x7F}, {0x7F, 4, 8, 0x10, 0x7F},
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 9, 9, 9, 6}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 9, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
    {1, 1, 0x7F, 1, 1}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 8, 0x14, 0x63},
    {7, 8, 0x70, 8, 7}, {0x61, 0x51, 0x49, 0x45, 0x43},
};
static void draw_text(u8* pixels, u32 x, u32 y, const char* text, u32 colour) {
    for (; *text; ++text, x += 6) {
        u32 letter = 0;
        while (kLetters[letter] && kLetters[letter] != *text) ++letter;
        for (u32 column = 0; column < 5; ++column)
            for (u32 row = 0; row < 7; ++row)
                if (kFont[kLetters[letter] ? letter : 0][column] >> row & 1) *(u32*)(pixels + (y + row) * kPitch + (x + column) * 4) = colour;
    }
}

// ---- objects
static void *g_device, *g_queue, *g_list, *g_allocator[kFrames], *g_fence, *g_event, *g_target[kFrames], *g_rtv_heap, *g_view_heap;
static void *g_root, *g_background, *g_quad, *g_triangle, *g_waves_pipeline, *g_text, *g_upload[kFrames], *g_waves;
static u8* g_upload_pixels[kFrames];
static u64 g_rtv_start, g_view_cpu, g_view_gpu;
static u32 g_rtv_step, g_view_step;

static void barrier(void* resource, u32 sync_before, u32 access_before, u32 layout_before, u32 sync_after, u32 access_after, u32 layout_after) {
    TextureBarrier b = {sync_before, sync_after, access_before, access_after, layout_before, layout_after, resource, {0, 1, 0, 1, 0, 1}, 0};
    BarrierGroup group = {1, 1, &b};
    CALL(void, g_list, kListBarrier, u32, const BarrierGroup*)(g_list, 1, &group);
}
enum { kAnyLayout = -1, kCommon = 0, kRenderTarget = 2, kUnordered = 3, kShaderRead = 6, kCopyDest = 8 };
enum { kSyncNone = 0, kSyncPixel = 0x10, kSyncTarget = 0x40, kSyncCompute = 0x80, kSyncCopy = 0x200 };
enum { kNoAccess = (int)0x80000000, kTargetAccess = 8, kUnorderedAccess = 0x10, kReadAccess = 0x80, kCopyAccess = 0x400 };

static void* make_texture(u32 width, u32 height, u32 flags, u32 heap_flags, enum Step step) {
    // As the retail title makes its render targets: slot 127, the console's layout word and a console bit above the PC flags.
    const HeapProperties heap = {1, 0, 0, 0, 0};
    const ResourceDesc1 desc = {{3, 0, width, height, 1, 1, kRgba8, 1, 0, 0x101, flags | 0x200000}, {0, 0, 0}};
    const ClearValue clear = {kRgba8, {0, 0, 0, 1}};
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevCommittedX, const HeapProperties*, u32, const ResourceDesc1*, u32, const ClearValue*, void*, u32, const u32*,
                        const Guid*, void**)(g_device, &heap, heap_flags, &desc, (u32)kAnyLayout, flags & 1 ? &clear : 0, 0, 0, 0, &kResource, &made);
    need(hr >= 0 && made, step, "a texture through device slot 127", hr);
    return made;
}

// A buffer for the text's pixels. On the title's own memory, which is how the retail title hands the GPU what it reads: physical pages
// mapped into a window for one frame, a committed block for the other. Else in an upload heap.
static void make_upload(u32 i, int own_memory) {
    const u64 bytes = kPitch * kTextH;
    const ResourceDesc desc = {1, 0, bytes, 1, 1, 1, 0, 1, 0, 1, 0};
    i32 hr;
    if (own_memory) {
        u64 count = 1, page = 0;
        if (i & 1) {
            g_upload_pixels[i] = XMemVirtualAlloc(0, bytes, 0x3000, 1, 4);
        } else {
            need(XMemAllocatePhysicalPages(0, &count, &page) && count == 1, kStepTexture, "XMemAllocatePhysicalPages", 0);
            void* const window = XMemVirtualAlloc(0, bytes, 0x20402000, 1, 4);
            g_upload_pixels[i] = window ? XMemMapPhysicalPages(window, count, &page) : 0;
        }
        need(g_upload_pixels[i] != 0, kStepTexture, "memory of the title's own", (i32)i);
        hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(g_device, g_upload_pixels[i], &desc,
                                                                                                               (u32)kAnyLayout, 0, &kResource, &g_upload[i]);
        need(hr >= 0 && g_upload[i], kStepTexture, "a buffer on the title's memory (device slot 133)", hr);
        return;
    }
    const HeapProperties heap = {2, 0, 0, 0, 0};
    hr = CALL(i32, g_device, kDevCommitted, const HeapProperties*, u32, const ResourceDesc*, u32, const void*, const Guid*, void**)(
        g_device, &heap, 0, &desc, 0xAC3, 0, &kResource, &g_upload[i]);
    need(hr >= 0 && g_upload[i], kStepTexture, "an upload buffer", hr);
    hr = CALL(i32, g_upload[i], kResourceMap, u32, const void*, void**)(g_upload[i], 0, 0, (void**)&g_upload_pixels[i]);
    need(hr >= 0 && g_upload_pixels[i], kStepTexture, "Map", hr);
}

static void make_device(void) {
    WndClass cls = {0};
    cls.size = sizeof cls;
    cls.proc = (void*)DefWindowProcA;
    cls.name = "VIaTestTitle";
    need(RegisterClassExA(&cls) != 0, kStepWindow, "RegisterClassExA", 0);
    void* window = CreateWindowExA(0, cls.name, "GTA VI Port test", 0x00CF0000, 0, 0, 3840, 2160, 0, 0, 0, 0);
    need(window != 0, kStepWindow, "CreateWindowExA", 0);
    ShowWindow(window, 1);
    say("window made", 0, 0);

    u64 memory[8] = {0};
    i32 hr = D3D12ConfigureVirtualMemoryX(memory);
    need(hr >= 0, kStepMemory, "D3D12ConfigureVirtualMemoryX", hr);
    hr = D3D12XboxCreateDevice(0, 0, &kDevice, &g_device);
    need(hr >= 0 && g_device, kStepDevice, "D3D12XboxCreateDevice", hr);
    say("device made", 0, 0);

    const u32 queue_desc[4] = {0, 0, 0, 0};
    hr = CALL(i32, g_device, kDevQueue, const u32*, const Guid*, void**)(g_device, queue_desc, &kQueue, &g_queue);
    need(hr >= 0 && g_queue, kStepQueue, "CreateCommandQueue", hr);
    hr = CALL(i32, g_device, kDevFence, u64, u32, const Guid*, void**)(g_device, 0, 0, &kFence, &g_fence);
    need(hr >= 0 && g_fence, kStepFence, "CreateFence", hr);
    g_event = CreateEventA(0, 0, 0, 0);
    need(g_event != 0, kStepFence, "CreateEventA", 0);
    for (u32 i = 0; i < kFrames; ++i) {
        hr = CALL(i32, g_device, kDevAllocator, u32, const Guid*, void**)(g_device, 0, &kAllocator, &g_allocator[i]);
        need(hr >= 0 && g_allocator[i], kStepList, "CreateCommandAllocator", hr);
    }
    hr = CALL(i32, g_device, kDevList, u32, u32, void*, void*, const Guid*, void**)(g_device, 0, 0, g_allocator[0], 0, &kList, &g_list);
    need(hr >= 0 && g_list, kStepList, "CreateCommandList", hr);
    hr = CALL0(i32, g_list, kListClose);
    need(hr >= 0, kStepList, "Close", hr);

    const u32 rtv_desc[4] = {2, kFrames, 0, 0};
    hr = CALL(i32, g_device, kDevHeap, const u32*, const Guid*, void**)(g_device, rtv_desc, &kHeap, &g_rtv_heap);
    need(hr >= 0 && g_rtv_heap, kStepTargets, "CreateDescriptorHeap", hr);
    g_rtv_start = CALL0(u64, g_rtv_heap, kHeapCpuStart);
    g_rtv_step = CALL(u32, g_device, kDevIncrement, u32)(g_device, 2);
    for (u32 i = 0; i < kFrames; ++i) {
        g_target[i] = make_texture(kWidth, kHeight, 1, 8, kStepTargets);
        CALL(void, g_device, kDevRtv, void*, const void*, u64)(g_device, g_target[i], 0, g_rtv_start + i * g_rtv_step);
    }
    say("render targets made", 0, 0);
}

static void* make_pipeline(const Bytecode* vs, const Bytecode* ps, int blended) {
    static PipelineDesc d;  // too large for a stack frame without a probe
    memset(&d, 0, sizeof d);
    d.root = g_root;
    d.vs = *vs;
    d.ps = *ps;
    for (u32 i = 0; i < 8; ++i) {
        const TargetBlend t = {(u32)blended, 0, blended ? 5u : 2u, blended ? 6u : 1u, 1, 2, 1, 1, 4, 15};  // SRC_ALPHA over INV_SRC_ALPHA
        d.blend.target[i] = t;
    }
    d.sample_mask = 0xFFFFFFFF;
    d.raster.fill = 3;
    d.raster.cull = 1;
    d.raster.depth_clip = 1;
    d.topology = 3;
    d.target_count = 1;
    d.target_format[0] = kRgba8;
    d.samples = 1;
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevPipeline, const PipelineDesc*, const Guid*, void**)(g_device, &d, &kPipeline, &made);
    need(hr >= 0 && made, kStepPipeline, "CreateGraphicsPipelineState (slot 10)", hr);
    return made;
}

// The retail title's route for nearly every pipeline: the console driver's own state words, and shaders named by the digest of their
// container in the records of each stage.
static void* make_native_pipeline(void) {
    static u32 a[95], b[20], records[2][8];
    a[0] = 0x4005d800;
    a[0x78 / 4] = 0xF;                                // CB_TARGET_MASK
    a[0xd0 / 4] = 1u << 30 | 4 | 5 << 8;              // CB_BLEND0: source alpha over
    a[0x9c / 4] = 1u << 19;                           // D3D clip space
    a[0xb8 / 4] = 7u << 4;                            // no depth
    ((u8*)b)[0x10] = kRgba8;
    b[0x1c / 4] = 0xFFFFFFFF;
    ((u8*)b)[0x25] = 1;                               // render targets
    ((u8*)b)[0x26] = 3;                               // triangles
    ((u8*)b)[0x28] = 1;                               // samples
    static NativeDesc d;
    memset(&d, 0, sizeof d);
    d.root = g_root;
    d.state_a.code = a;
    d.state_a.size = sizeof a;
    d.state_b.code = b;
    d.state_b.size = sizeof b;
    const u8* const digest[2] = {kTriangleVsDigest, kTrianglePsDigest};
    for (u32 i = 0; i < 2; ++i) {
        records[i][0] = 0x43;
        memcpy(&records[i][1], digest[i], 16);
        d.stage[i].records.code = records[i];
        d.stage[i].records.size = sizeof records[i];
    }
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevNative, const NativeDesc*, const Guid*, void**)(g_device, &d, &kPipeline, &made);
    need(hr >= 0 && made, kStepNative, "a native pipeline (device slot 57)", hr);
    return made;
}

static void make_content(u32 scene) {
    if (!scene) return;
    // Parameter 0: eight constants; 1: the table of textures to read; 2: the table of textures to write.
    static const Range read = {0, 2, 0, 0, 0}, write = {1, 1, 0, 0, 0};
    static RootParameter p[3];
    p[0].type = 1;
    p[0].u.constants.count = 8;
    p[1].u.table.count = 1;
    p[1].u.table.ranges = &read;
    p[2].u.table.count = 1;
    p[2].u.table.ranges = &write;
    const RootDesc root = {3, p, 0, 0, 0};
    void *blob = 0, *error = 0;
    i32 hr = D3D12SerializeRootSignature(&root, 1, &blob, &error);
    need(hr >= 0 && blob, kStepRoot, "D3D12SerializeRootSignature", hr);
    hr = CALL(i32, g_device, kDevRoot, u32, const void*, u64, const Guid*, void**)(g_device, 0, CALL0(void*, blob, kBlobPointer),
                                                                                  CALL0(u64, blob, kBlobSize), &kRoot, &g_root);
    need(hr >= 0 && g_root, kStepRoot, "CreateRootSignature", hr);
    g_background = make_pipeline(&kFullscreenVs, &kBackgroundPs, 0);
    say("pipelines made", 0, 0);
    if (scene & kNative) {
        g_triangle = make_native_pipeline();
        say("native pipeline made", 0, 0);
    }
    if (!(scene & (kTexture | kCompute))) return;

    const u32 view_desc[4] = {0, 4, 1, 0};
    hr = CALL(i32, g_device, kDevHeap, const u32*, const Guid*, void**)(g_device, view_desc, &kHeap, &g_view_heap);
    need(hr >= 0 && g_view_heap, kStepTexture, "CreateDescriptorHeap", hr);
    g_view_cpu = CALL0(u64, g_view_heap, kHeapCpuStart);
    g_view_gpu = CALL0(u64, g_view_heap, kHeapGpuStart);
    g_view_step = CALL(u32, g_device, kDevIncrement, u32)(g_device, 0);
    g_quad = make_pipeline(&kQuadVs, &kQuadPs, 1);
    SrvDesc srv = {kRgba8, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    if (scene & kTexture) {
        g_text = make_texture(kTextW, kTextH, 0, 0, kStepTexture);
        CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_text, &srv, g_view_cpu + kSrvText * g_view_step);
        for (u32 i = 0; i < kFrames; ++i) make_upload(i, scene & kMemory);
        say("text texture made", 0, 0);
    }
    if (scene & kCompute) {
        g_waves = make_texture(256, 256, 4, 0, kStepCompute);
        CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_waves, &srv, g_view_cpu + kSrvWaves * g_view_step);
        const UavDesc uav = {kRgba8, 4, {{0, 0}}};
        CALL(void, g_device, kDevUav, void*, void*, const UavDesc*, u64)(g_device, g_waves, 0, &uav, g_view_cpu + kUavWaves * g_view_step);
        const ComputeDesc desc = {g_root, kWavesCs, 0, {0, 0}, 0};
        hr = CALL(i32, g_device, kDevCompute, const ComputeDesc*, u64, u64, const Guid*, void**)(g_device, &desc, 0, 0, &kPipeline, &g_waves_pipeline);
        need(hr >= 0 && g_waves_pipeline, kStepCompute, "CreateComputePipelineState (slot 62)", hr);
        say("compute pipeline made", 0, 0);
    }
}

typedef struct { f32 seconds, aspect, rect[4]; u32 texture, frame; } Constants;

static void draw_quad(Constants* c, f32 left, f32 bottom, f32 right, f32 top, u32 texture) {
    c->rect[0] = left;
    c->rect[1] = bottom;
    c->rect[2] = right;
    c->rect[3] = top;
    c->texture = texture;
    CALL(void, g_list, kListConstants, u32, u32, const void*, u32)(g_list, 0, 8, c, 0);
    CALL(void, g_list, kListDraw, u32, u32, u32, u32)(g_list, 6, 1, 0, 0);
}

static void record(u32 scene, u64 frame, u32 slot, f32 seconds) {
    i32 hr = CALL0(i32, g_allocator[slot], kAllocatorReset);
    need(hr >= 0, kStepFrame, "the allocator's Reset", hr);
    hr = CALL(i32, g_list, kListReset, void*, void*)(g_list, g_allocator[slot], 0);
    need(hr >= 0, kStepFrame, "the list's Reset (slot 139)", hr);
    Constants c = {seconds, (f32)kWidth / kHeight, {0, 0, 0, 0}, 0, (u32)frame};
    if (g_view_heap) CALL(void, g_list, kListHeaps, u32, void* const*)(g_list, 1, &g_view_heap);
    if (scene & kTexture) {
        u8* const pixels = g_upload_pixels[slot];
        for (u32 i = 0; i < kPitch * kTextH / 4; ++i) ((u32*)pixels)[i] = 0xB0000000;
        char line[48];
        draw_text(pixels, 8, 6, "GTA VI PORT - TEST PROGRAM", 0xFFFFFFFF);
        draw_text(pixels, 8, 18, "OUR OWN CODE. NOT THE GAME.", 0xFF50C8FF);
        draw_text(pixels, 8, 34, "X86-64 WINDOWS CODE ON ARM64", 0xFFC0C0C0);
        put_number(put(line, "FRAME "), frame, 10, 6);
        draw_text(pixels, 8, 48, line, 0xFF80FF80);
        barrier(g_text, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCopy, kCopyAccess, kCopyDest);
        const CopyLocation to = {g_text, 0, {{0}}}, from = {g_upload[slot], 1, {{0, kRgba8, kTextW, kTextH, 1, kPitch}}};
        CALL(void, g_list, kListCopyTexture, const CopyLocation*, u32, u32, u32, const CopyLocation*, const void*)(g_list, &to, 0, 0, 0, &from, 0);
        barrier(g_text, kSyncCopy, kCopyAccess, kCopyDest, kSyncPixel, kReadAccess, kShaderRead);
    }
    if (scene & kCompute) {
        barrier(g_waves, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCompute, kUnorderedAccess, kUnordered);
        CALL(void, g_list, kListComputeRoot, void*)(g_list, g_root);
        CALL(void, g_list, kListPipeline, void*)(g_list, g_waves_pipeline);
        CALL(void, g_list, kListComputeConstants, u32, u32, const void*, u32)(g_list, 0, 8, &c, 0);
        CALL(void, g_list, kListComputeTable, u32, u64)(g_list, 2, g_view_gpu + kUavWaves * g_view_step);
        CALL(void, g_list, kListDispatch, u32, u32, u32)(g_list, 32, 32, 1);
        barrier(g_waves, kSyncCompute, kUnorderedAccess, kUnordered, kSyncPixel, kReadAccess, kShaderRead);
    }
    const u64 target = g_rtv_start + slot * g_rtv_step;
    barrier(g_target[slot], kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncTarget, kTargetAccess, kRenderTarget);
    CALL(void, g_list, kListTargets, u32, const u64*, u32, const u64*)(g_list, 1, &target, 0, 0);
    const u32 step = (u32)(frame / 30 % 3);  // red, green, blue: half a second each
    const f32 colour[4] = {step == 0 ? 0.8f : 0.1f, step == 1 ? 0.6f : 0.1f, step == 2 ? 0.9f : 0.1f, 1};
    CALL(void, g_list, kListClear, u64, const f32*, u32, const void*)(g_list, target, colour, 0, 0);
    if (scene & kDraw) {
        const f32 viewport[6] = {0, 0, kWidth, kHeight, 0, 1};
        const i32 scissor[4] = {0, 0, kWidth, kHeight};
        CALL(void, g_list, kListViewports, u32, const f32*)(g_list, 1, viewport);
        CALL(void, g_list, kListScissors, u32, const i32*)(g_list, 1, scissor);
        CALL(void, g_list, kListTopology, u32)(g_list, 4);
        CALL(void, g_list, kListRoot, void*)(g_list, g_root);
        CALL(void, g_list, kListPipeline, void*)(g_list, g_background);
        CALL(void, g_list, kListConstants, u32, u32, const void*, u32)(g_list, 0, 8, &c, 0);
        CALL(void, g_list, kListDraw, u32, u32, u32, u32)(g_list, 3, 1, 0, 0);
        if (scene & kNative) {
            CALL(void, g_list, kListPipeline, void*)(g_list, g_triangle);
            CALL(void, g_list, kListDraw, u32, u32, u32, u32)(g_list, 3, 1, 0, 0);
        }
        if (g_quad) {
            CALL(void, g_list, kListPipeline, void*)(g_list, g_quad);
            CALL(void, g_list, kListTable, u32, u64)(g_list, 1, g_view_gpu);
            if (scene & kTexture) draw_quad(&c, -0.9625f, 0.4f, 0.2375f, 0.933333f, kSrvText);
            if (scene & kCompute) draw_quad(&c, 0.5f, -0.92f, 0.95f, -0.12f, kSrvWaves);
        }
    }
    barrier(g_target[slot], kSyncTarget, kTargetAccess, kRenderTarget, kSyncNone, kNoAccess, kCommon);
    hr = CALL0(i32, g_list, kListClose);
    need(hr >= 0, kStepFrame, "the list's Close", hr);
}

static int closed(void) {
    Msg m;
    while (PeekMessageA(&m, 0, 0, 0, 1)) {
        if (m.message == 0x12) return 1;  // WM_QUIT
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    return 0;
}

void start(void) {
    const char* const line = GetCommandLineA();
    const char* const name = option(line, "scene=");
    const u32 scene = is(name, "clear") ? kClear : is(name, "draw") ? kDraw : is(name, "native") ? kDraw | kNative
                      : is(name, "texture") ? kDraw | kTexture : is(name, "memory") ? kDraw | kTexture | kMemory
                      : is(name, "compute") ? kDraw | kCompute : kAll;
    u64 frames = 0;
    for (const char* p = option(line, "frames="); p && *p >= '0' && *p <= '9'; ++p) frames = frames * 10 + (u64)(*p - '0');
    say("scene ", scene, 10);
    make_device();
    make_content(scene);

    i32 hr = CALL(i32, g_device, kDevInterval, void*, u32, u32, u32)(g_device, 0, 16667, 1, 0);
    need(hr >= 0, kStepInterval, "SetFrameIntervalX", hr);
    hr = CALL(i32, g_device, kDevSchedule, u32, u32, const void*, u32)(g_device, 0, 0, 0, 0);
    need(hr >= 0, kStepInterval, "ScheduleFrameEventX", hr);

    const u64 began = GetTickCount64();
    u64 frame = 0;
    for (; (!frames || frame < frames) && !closed(); ++frame) {
        u64 token = 0;
        hr = CALL(i32, g_device, kDevWaitFrame, u32, u32, const void*, u32, u64*)(g_device, 0, 0xFFFFFFFF, 0, 0, &token);
        need(hr >= 0, kStepFrame, "WaitFrameEventX", hr);
        const u32 slot = (u32)(frame % kFrames);
        if (frame >= kFrames) {  // the frame that used this allocator last must be done
            const u64 value = frame - kFrames + 1;
            if (CALL0(u64, g_fence, kFenceValue) < value) {
                hr = CALL(i32, g_fence, kFenceEvent, u64, void*)(g_fence, value, g_event);
                need(hr >= 0, kStepWait, "SetEventOnCompletion", hr);
                need(WaitForSingleObject(g_event, 20000) == 0, kStepWait, "the GPU did not finish a frame in 20 s", 0);
            }
        }
        record(scene, frame, slot, (f32)(GetTickCount64() - began) / 1000.0f);
        CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_list);
        hr = CALL(i32, g_queue, kQueueSignal, void*, u64)(g_queue, g_fence, frame + 1);
        need(hr >= 0, kStepFrame, "Signal (queue slot 16)", hr);
        const Plane plane = {token, 1, &g_target[slot], 0, 0, 0, 0, 0, 0, 0};
        hr = CALL(i32, g_queue, kQueuePresent, u32, const Plane*, const void*)(g_queue, 1, &plane, 0);
        need(hr >= 0, kStepPresent, "PresentX (queue slot 32)", hr);
        if (!frame) say("first frame presented", 0, 0);
    }
    if (frame && CALL0(u64, g_fence, kFenceValue) < frame) {
        CALL(i32, g_fence, kFenceEvent, u64, void*)(g_fence, frame, g_event);
        need(WaitForSingleObject(g_event, 20000) == 0, kStepWait, "the GPU did not finish the last frame in 20 s", 0);
    }
    say("milliseconds ", GetTickCount64() - began, 10);
    say("PASSED, frames ", frame, 10);
    ExitProcess(0);
}
