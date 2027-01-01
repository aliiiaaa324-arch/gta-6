// A small x86-64 Windows program that takes the game's path through the engine, to find out whether a run works from Play to picture
// before any game file is involved. It is our own code and holds no game data. build.py compiles it into package/.
//
// It does what the retail title does, with the console's calls (vtable slots of the Xbox D3D12, docs in d3d12_vulkan/shims): a window
// through user32, D3D12XboxCreateDevice, resources through device slot 127, the console's frame loop (device slots 78 to 80), barriers
// through list slot 146, a pipeline through slot 57 (the native description) and one through slot 10, textures read through descriptor
// tables, buffers placed on its own memory (device slot 133), a compute pass, lists recorded by several threads at once, two queues that
// wait for each other's values in memory (list slots 71 to 74), a compressed picture with its smaller sizes in its own memory (slots 133
// and 70), a frame in many small submissions with its views in the title's own memory (device slot 14), and PresentX with a frame token.
//
// The scene "load" is the app's frame test: about as many commands as one picture of the retail title takes, 4,608 draws in 24 lists of
// several threads, 1,024 dispatches and 27 submissions, but hardly any work for the graphics chip. "world" is the same with the memory that
// the retail title has beside it: views and constants in one heap of 38 MiB, of which each list changes some 7,000 places, and 64 MiB of its
// pages in an order of their own. An engine that keeps copies for the GPU has to look all of it through before a submission.
//
// Command line, all optional: "scene=clear|draw|native|texture|memory|compute|threads|burst|levels|load|world|all" (all, which is each but
// burst, load, world and levels: that one needs a graphics chip that reads BC1), "frames=N" and "seconds=N" (0: until the window closes). The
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
IMPORT void* CreateSemaphoreW(void*, i32, i32, const u16*);
IMPORT i32 ReleaseSemaphore(void*, i32, i32*);
IMPORT i32 SetEvent(void*);
IMPORT void* CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT i32 SwitchToThread(void);
IMPORT void AcquireSRWLockExclusive(void**);
IMPORT void ReleaseSRWLockExclusive(void**);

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
// What a console title asks its lists for: an interface no PC has, and here also one that nobody knows (the list is the answer to both).
static const Guid kConsoleList = {0xc3827890, 0x4024, 0x474c, {0x98, 0xcf, 0x64, 0x5b, 0x51, 0xdc, 0x48, 0x74}};
static const Guid kUnknownList = {0x6c656f6e, 0x6964, 0x6100, {0x74, 0x65, 0x73, 0x74, 0x6c, 0x69, 0x73, 0x74}};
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
    kRelease = 2, kFenceValue = 8, kFenceEvent = 9, kQueueExecute = 10, kQueueSignal = 16, kQueueWait = 17, kQueuePresent = 32,
    kDevQueue = 8, kDevAllocator = 9, kDevPipeline = 10, kDevList = 12, kDevHeap = 14, kDevIncrement = 15, kDevRoot = 16, kDevSrv = 18,
    kDevUav = 19, kDevRtv = 20, kDevCommitted = 27, kDevFence = 36, kDevQueueX = 48, kDevNative = 57, kDevCompute = 62, kDevListX = 73,
    kDevPlacedView = 70, kDevInterval = 78,
    kDevSchedule = 79, kDevWaitFrame = 80, kDevCommittedX = 127, kDevPlacedX = 133,
    kListClose = 9, kListDraw = 12, kListDispatch = 14, kListCopyTexture = 16, kListTopology = 20, kListViewports = 21, kListScissors = 22,
    kListPipeline = 25, kListHeaps = 32, kListComputeRoot = 33, kListRoot = 34, kListComputeTable = 35, kListTable = 36,
    kListComputeConstants = 39, kListConstants = 40, kListTargets = 50, kListClear = 52, kListWrite32 = 71, kListWrite64 = 72,
    kListWait64 = 74, kListReset = 139, kListBarrier = 146,
};

typedef struct { u32 type, cpu_page, pool, node, visible; } HeapProperties;
typedef struct { u32 dimension; u64 alignment, width; u32 height; u16 depth, mips; u32 format, samples, quality, layout, flags; } ResourceDesc;
typedef struct { u32 dimension; u64 alignment, width; u32 height; u16 depth, mips; u32 format, samples, quality, layout, flags, mip_region[3]; } ResourceDesc1;
_Static_assert(sizeof(ResourceDesc1) == 64, "D3D12_RESOURCE_DESC1");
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
    kStepTexture, kStepCompute, kStepInterval, kStepFrame, kStepPresent, kStepWait, kStepThreads, kStepOrder, kStepLevels,
};
enum { kWidth = 1280, kHeight = 720, kTextW = 256, kTextH = 64, kPitch = 1024, kFrames = 2, kRgba8 = 28 };
enum { kClear = 0, kDraw = 1, kNative = 2, kTexture = 4, kCompute = 8, kMemory = 16, kThreads = 32, kAll = 63, kLevels = 64, kBurst = 128, kLoad = 256, kWorld = 512, kRhythm = 1024 };
enum { kWorkers = 4, kJobs = 8, kTile = 32, kTurns = 2 * kFrames };
enum { kSide = 1024, kPiece = 256, kBc1 = 71, kNextAt = 10, kLargestAt = 20, kCopyAt = 30 };  // pictures with levels, and what comes when
enum { kSrvText = 0, kSrvWaves = 1, kUavWaves = 2, kSrvTiles = 3, kSrvLevels = kSrvTiles + kFrames * kJobs, kSrvTurns = kSrvLevels + 7 };
enum { kFields = 24, kRowsOfField = 2, kColumns = 96, kDots = 8, kSrvDots = kSrvTurns + kTurns * kJobs };  // of the scene load
enum { kHops = 4, kUavHops = kSrvDots + kDots };  // of the scene rhythm
enum { kViews = kUavHops + kHops, kViewBytes = 32 };
enum { kWorldHeap = 38 << 20, kWorldViews = 11 << 20, kOfAList = 224 << 10, kViewsOfAList = 512, kApart = 4, kPagesApart = 256 };  // of the scene world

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
static u64 number_of(const char* line, const char* key) {
    u64 n = 0;
    for (const char* p = option(line, key); p && *p >= '0' && *p <= '9'; ++p) n = n * 10 + (u64)(*p - '0');
    return n;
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
static void *g_root, *g_background, *g_quad, *g_triangle, *g_waves_pipeline, *g_text, *g_upload[kFrames], *g_waves, *g_levels, *g_piece;
static u8* g_window;
static u8* g_upload_pixels[kFrames];
static u64 g_rtv_start, g_view_cpu, g_view_gpu;
static u32 g_rtv_step, g_view_step;

static void barrier(void* list, void* resource, u32 sync_before, u32 access_before, u32 layout_before, u32 sync_after, u32 access_after, u32 layout_after) {
    TextureBarrier b = {sync_before, sync_after, access_before, access_after, layout_before, layout_after, resource, {0, 1, 0, 1, 0, 1}, 0};
    BarrierGroup group = {1, 1, &b};
    CALL(void, list, kListBarrier, u32, const BarrierGroup*)(list, 1, &group);
}
enum { kAnyLayout = -1, kCommon = 0, kRenderTarget = 2, kUnordered = 3, kShaderRead = 6, kCopySource = 7, kCopyDest = 8 };
enum { kSyncNone = 0, kSyncPixel = 0x10, kSyncTarget = 0x40, kSyncCompute = 0x80, kSyncCopy = 0x200 };
enum { kNoAccess = (int)0x80000000, kTargetAccess = 8, kUnorderedAccess = 0x10, kReadAccess = 0x80, kCopyAccess = 0x400, kCopyRead = 0x800 };

static void* make_texture(u32 format, u32 width, u32 height, u32 flags, u32 heap_flags, enum Step step) {
    // As the retail title makes its render targets: slot 127, the console's layout word and a console bit above the PC flags.
    const HeapProperties heap = {1, 0, 0, 0, 0};
    const ResourceDesc1 desc = {3, 0, width, height, 1, 1, format, 1, 0, 0x101, flags | 0x200000, {0, 0, 0}};
    const ClearValue clear = {kRgba8, {0, 0, 0, 1}};
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevCommittedX, const HeapProperties*, u32, const ResourceDesc1*, u32, const ClearValue*, void*, u32, const u32*,
                        const Guid*, void**)(g_device, &heap, heap_flags, &desc, (u32)kAnyLayout, flags & 1 ? &clear : 0, 0, 0, 0, &kResource, &made);
    need(hr >= 0 && made, step, "a texture through device slot 127", hr);
    return made;
}

// A buffer for the text's pixels. On the title's own memory, which is how the retail title hands the GPU what it reads: physical pages
// mapped into a window for one frame, a committed block for the other. Else in an upload heap.
static void* make_upload(u32 i, int own_memory, u8** pixels) {
    const u64 bytes = kPitch * kTextH;
    const ResourceDesc desc = {1, 0, bytes, 1, 1, 1, 0, 1, 0, 1, 0};
    void* made = 0;
    i32 hr;
    if (own_memory) {
        u64 count = 1, page = 0;
        if (i & 1) {
            *pixels = XMemVirtualAlloc(0, bytes, 0x3000, 1, 4);
        } else {
            need(XMemAllocatePhysicalPages(0, &count, &page) && count == 1, kStepTexture, "XMemAllocatePhysicalPages", 0);
            void* const window = XMemVirtualAlloc(0, bytes, 0x20402000, 1, 4);
            *pixels = window ? XMemMapPhysicalPages(window, count, &page) : 0;
        }
        need(*pixels != 0, kStepTexture, "memory of the title's own", (i32)i);
        hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(g_device, *pixels, &desc,
                                                                                                               (u32)kAnyLayout, 0, &kResource, &made);
        need(hr >= 0 && made, kStepTexture, "a buffer on the title's memory (device slot 133)", hr);
        return made;
    }
    const HeapProperties heap = {2, 0, 0, 0, 0};
    hr = CALL(i32, g_device, kDevCommitted, const HeapProperties*, u32, const ResourceDesc*, u32, const void*, const Guid*, void**)(
        g_device, &heap, 0, &desc, 0xAC3, 0, &kResource, &made);
    need(hr >= 0 && made, kStepTexture, "an upload buffer", hr);
    hr = CALL(i32, made, kResourceMap, u32, const void*, void**)(made, 0, 0, (void**)pixels);
    need(hr >= 0 && *pixels, kStepTexture, "Map", hr);
    return made;
}

static void make_device(void) {
    WndClass cls = {0};
    cls.size = sizeof cls;
    cls.proc = (void*)DefWindowProcA;
    cls.name = "VIaTestTitle";
    need(RegisterClassExA(&cls) != 0, kStepWindow, "RegisterClassExA", 0);
    void* window = CreateWindowExA(0, cls.name, "Leonida frame test", 0x00CF0000, 0, 0, 3840, 2160, 0, 0, 0, 0);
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
        g_target[i] = make_texture(kRgba8, kWidth, kHeight, 1, 8, kStepTargets);
        CALL(void, g_device, kDevRtv, void*, const void*, u64)(g_device, g_target[i], 0, g_rtv_start + i * g_rtv_step);
    }
    say("render targets made", 0, 0);
}

static void* make_pipeline(const Bytecode* vs, const Bytecode* ps, int blended) {
    PipelineDesc d;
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
static void* make_native_pipeline(const u8* vs, const u8* ps) {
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
    const u8* const digest[2] = {vs, ps};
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

// How the retail title holds its pictures: BC1 texels with every smaller size, in the console's tiled order (64 KiB tiles: the sizes from
// 256 texels down in the first, then the 512 texels, then the largest), in memory of its own that no GPU copy fills. Each size has a
// colour of its own here, so a view shows which one it reads.
enum { kTilePage = 0x10000, kSmall = 1, kHalf = 2, kWhole = 8 };  // pages of 64 KiB
static const u64 kBlue = 0x001F001F, kGreen = 0x07E007E0, kOrange = 0xFC00FC00;  // blocks of sixteen texels of one colour

static void paint(void* page, u32 count, u64 block) {
    for (u32 i = 0; i < count * (kTilePage / 8); ++i) ((u64*)page)[i] = block;
}
static void* place_levels(void* texels) {
    const ResourceDesc desc = {3, 0, kSide, kSide, 1, 11, kBc1, 1, 0, 0x109, 0};
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(
        g_device, texels, &desc, (u32)kAnyLayout, 0, &kResource, &made);
    need(hr >= 0 && made, kStepLevels, "a texture on the title's memory (device slot 133)", hr);
    return made;
}
static void view_levels(const void* texels, u32 first, u32 slot) {
    const ResourceDesc desc = {3, 0, kSide, kSide, 1, 11, kBc1, 1, 0, 0x109, 0};
    const struct { SrvDesc view; const void* texels; u64 more[2]; } view = {{kBc1, 4, 0x1688, 0, {{first, 11 - first, 0, 0}}}, texels, {0, 0}};
    CALL(void, g_device, kDevPlacedView, const ResourceDesc*, const void*, u64)(g_device, &desc, &view, g_view_cpu + slot * g_view_step);
}
// Pages behind a part of the window, painted.
static void arrive(u32 first, u32 count, u64 block) {
    u64 pages[kWhole], got = count;
    need(XMemAllocatePhysicalPages(0, &got, pages) && got == count, kStepLevels, "XMemAllocatePhysicalPages", 0);
    void* const at = XMemMapPhysicalPages(g_window + first * kTilePage, count, pages);
    need(at != 0, kStepLevels, "XMemMapPhysicalPages", 0);
    paint(at, count, block);
}

static void make_levels(void) {
    u8* const texels = XMemVirtualAlloc(0, (kSmall + kHalf + kWhole) * kTilePage, 0x3000, 1, 4);
    need(texels != 0, kStepLevels, "XMemVirtualAlloc", 0);
    paint(texels, kSmall, kBlue);
    paint(texels + kSmall * kTilePage, kHalf, kGreen);
    paint(texels + (kSmall + kHalf) * kTilePage, kWhole, kOrange);
    g_levels = place_levels(texels);
    view_levels(texels, 0, kSrvLevels);
    view_levels(texels, 1, kSrvLevels + 1);
    view_levels(texels, 3, kSrvLevels + 2);
    // Another as the title streams them in: a window of addresses, pages behind it for one size after the other, and a view from each.
    g_window = XMemVirtualAlloc(0, (kSmall + kHalf + kWhole) * kTilePage, 0x20402000, 1, 4);
    need(g_window != 0, kStepLevels, "XMemVirtualAlloc of a window", 0);
    arrive(0, kSmall, kBlue);
    place_levels(g_window);
    view_levels(g_window, 2, kSrvLevels + 4);
    g_piece = make_texture(kBc1, kPiece, kPiece, 0, 0, kStepLevels);
    const SrvDesc srv = {kBc1, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_piece, &srv, g_view_cpu + (kSrvLevels + 3) * g_view_step);
    say("picture with levels made", 0, 0);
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
        g_triangle = make_native_pipeline(kTriangleVsDigest, kTrianglePsDigest);
        say("native pipeline made", 0, 0);
    }
    if (!(scene & (kTexture | kCompute | kThreads | kLevels | kBurst))) return;

    struct { u32 type, count, visible, node; void* memory; u64 bytes; } view_desc = {0, kViews, 1, 0, 0, 0};
    if (scene & (kBurst | kWorld)) {  // as the retail title's: in its own memory, whose place and size follow the PC's description
        if (scene & kWorld) view_desc.count = kWorldHeap / kViewBytes;
        view_desc.memory = XMemVirtualAlloc(0, scene & kWorld ? kWorldHeap : 0x10000, 0x3000, 1, 4);
        view_desc.bytes = view_desc.count * kViewBytes;
        need(view_desc.memory != 0, kStepTexture, "memory for the views", 0);
    }
    hr = CALL(i32, g_device, kDevHeap, const void*, const Guid*, void**)(g_device, &view_desc, &kHeap, &g_view_heap);
    need(hr >= 0 && g_view_heap, kStepTexture, "CreateDescriptorHeap", hr);
    g_view_cpu = CALL0(u64, g_view_heap, kHeapCpuStart);
    need(!view_desc.memory || g_view_cpu == (u64)view_desc.memory, kStepTexture, "a heap in the title's own memory (device slot 14)", 0);
    g_view_gpu = CALL0(u64, g_view_heap, kHeapGpuStart);
    g_view_step = CALL(u32, g_device, kDevIncrement, u32)(g_device, 0);
    g_quad = make_pipeline(&kQuadVs, &kQuadPs, 1);
    SrvDesc srv = {kRgba8, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    if (scene & kTexture) {
        g_text = make_texture(kRgba8, kTextW, kTextH, 0, 0, kStepTexture);
        CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_text, &srv, g_view_cpu + kSrvText * g_view_step);
        for (u32 i = 0; i < kFrames; ++i) g_upload[i] = make_upload(i, scene & kMemory, &g_upload_pixels[i]);
        say("text texture made", 0, 0);
    }
    if (scene & kLevels) make_levels();
    if (scene & kCompute) {
        g_waves = make_texture(kRgba8, 256, 256, 4, 0, kStepCompute);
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

static void draw_quad(void* list, Constants* c, f32 left, f32 bottom, f32 right, f32 top, u32 texture) {
    c->rect[0] = left;
    c->rect[1] = bottom;
    c->rect[2] = right;
    c->rect[3] = top;
    c->texture = texture;
    CALL(void, list, kListConstants, u32, u32, const void*, u32)(list, 0, 8, c, 0);
    CALL(void, list, kListDraw, u32, u32, u32, u32)(list, 6, 1, 0, 0);
}

// A corner of the largest size into a texture of its own, once.
static void copy_piece(void* list) {
    static const u32 corner[6] = {0, 0, 0, kPiece, kPiece, 1};
    const CopyLocation to = {g_piece, 0, {{0}}}, from = {g_levels, 0, {{0}}};
    barrier(list, g_levels, kSyncPixel, kReadAccess, kShaderRead, kSyncCopy, kCopyRead, kCopySource);
    barrier(list, g_piece, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCopy, kCopyAccess, kCopyDest);
    CALL(void, list, kListCopyTexture, const CopyLocation*, u32, u32, u32, const CopyLocation*, const void*)(list, &to, 0, 0, 0, &from, corner);
    barrier(list, g_piece, kSyncCopy, kCopyAccess, kCopyDest, kSyncPixel, kReadAccess, kShaderRead);
    barrier(list, g_levels, kSyncCopy, kCopyRead, kCopySource, kSyncPixel, kReadAccess, kShaderRead);
}

static void begin(void* list, void* allocator) {
    i32 hr = CALL0(i32, allocator, kAllocatorReset);
    need(hr >= 0, kStepFrame, "the allocator's Reset", hr);
    hr = CALL(i32, list, kListReset, void*, void*)(list, allocator, 0);
    need(hr >= 0, kStepFrame, "the list's Reset (slot 139)", hr);
    if (g_view_heap) CALL(void, list, kListHeaps, u32, void* const*)(list, 1, &g_view_heap);
}
static void end(void* list) {
    const i32 hr = CALL0(i32, list, kListClose);
    need(hr >= 0, kStepFrame, "the list's Close", hr);
}

static void look_at(void* list, f32 left, f32 top, f32 width, f32 height) {
    const f32 viewport[6] = {left, top, width, height, 0, 1};
    CALL(void, list, kListViewports, u32, const f32*)(list, 1, viewport);
}
static void draw_on(void* list, u64 target) {
    const i32 scissor[4] = {0, 0, kWidth, kHeight};
    CALL(void, list, kListTargets, u32, const u64*, u32, const u64*)(list, 1, &target, 0, 0);
    look_at(list, 0, 0, kWidth, kHeight);
    CALL(void, list, kListScissors, u32, const i32*)(list, 1, scissor);
    CALL(void, list, kListTopology, u32)(list, 4);
    if (g_root) CALL(void, list, kListRoot, void*)(list, g_root);
}

static void dispatch_waves(void* list, Constants* c, int each_group) {
    barrier(list, g_waves, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCompute, kUnorderedAccess, kUnordered);
    CALL(void, list, kListComputeRoot, void*)(list, g_root);
    CALL(void, list, kListPipeline, void*)(list, g_waves_pipeline);
    CALL(void, list, kListComputeTable, u32, u64)(list, 2, g_view_gpu + kUavWaves * g_view_step);
    for (u32 i = 0; i < (each_group ? 1024 : 1); ++i) {
        const u32 first[2] = {i % 32, i / 32};  // of the groups; the shader reads the rectangle's first two numbers as this
        memcpy(c->rect, first, sizeof first);
        CALL(void, list, kListComputeConstants, u32, u32, const void*, u32)(list, 0, 8, c, 0);
        if (each_group) CALL(void, list, kListDispatch, u32, u32, u32)(list, 1, 1, 1);
        else CALL(void, list, kListDispatch, u32, u32, u32)(list, 32, 32, 1);
    }
}

// ---- threads: in small, how the retail title makes a frame. Threads take jobs from a counter; each job makes a texture, a descriptor and
// its own memory and records a list with them while the others do the same. The waves go to a second queue, and the two queues wait for
// each other's values in memory. The main thread polls memory for what the jobs and the GPU write: on a phone's processor that only works
// when every store that says "ready" is seen after the ones before it.
typedef struct {
    void *list, *pipeline, *allocator[kFrames], *upload[kFrames], *texture[kFrames];
    u8* pixels[kFrames];
    u64 note[4];         // what the job did, written before
    volatile u64 ready;  // the frame it did it for, plus one
} Job;
static Job g_job[kJobs];
static struct { u64 frame; u32 slot; f32 seconds; } g_now;
static volatile i32 g_next, g_left;
static void *g_work, *g_jobs_done, *g_lock;
static u64 g_jobs_of[kWorkers + 1];  // under g_lock
static void *g_waves_queue, *g_waves_list, *g_waves_allocator[kFrames], *g_end_list, *g_end_allocator[kFrames];
enum { kBegun, kComputed, kDrawn, kValues, kAtLeast = 7 };
static volatile u64* g_values;  // in the title's own memory: what the first queue has begun, the second has computed, the first has drawn

static void* make_list(u32 type, void** allocators) {
    for (u32 i = 0; i < kFrames; ++i) {
        const i32 hr = CALL(i32, g_device, kDevAllocator, u32, const Guid*, void**)(g_device, type, &kAllocator, &allocators[i]);
        need(hr >= 0 && allocators[i], kStepThreads, "CreateCommandAllocator", hr);
    }
    const u32 desc[2] = {type, 0};
    void* list = 0;
    const i32 hr = CALL(i32, g_device, kDevListX, const u32*, void*, void*, const Guid*, void**)(g_device, desc, allocators[0], 0, type == 2 ? &kConsoleList : &kUnknownList, &list);
    need(hr >= 0 && list, kStepThreads, "CreateCommandListX (device slot 73)", hr);
    end(list);
    return list;
}

// The texels of a tile: one of eight colours with a white edge, and a digit.
static void paint_tile(u8* pixels, u32 look, u32 digit) {
    const u32 colour = 0xFF000000 | (look & 1 ? 0xC0 : 0x30) | (look & 2 ? 0xC000 : 0x3000) | (look & 4 ? 0xC00000 : 0x300000);
    for (u32 y = 0; y < kTile; ++y)
        for (u32 x = 0; x < kTile; ++x) ((u32*)(pixels + y * kPitch))[x] = x % (kTile - 1) && y % (kTile - 1) ? colour : 0xFFFFFFFF;
    const char number[2] = {(char)('1' + digit), 0};
    draw_text(pixels, 13, 12, number, 0xFFFFFFFF);
}
// The list that copies a tile's texels into its texture and draws it, at the tile's place in this frame.
static void record_tile(void* list, void* allocator, void* pipeline, void* texture, void* texels, u64 offset, u32 view, u32 id) {
    begin(list, allocator);
    barrier(list, texture, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCopy, kCopyAccess, kCopyDest);
    const CopyLocation to = {texture, 0, {{0}}}, from = {texels, 1, {{offset, kRgba8, kTile, kTile, 1, kPitch}}};
    CALL(void, list, kListCopyTexture, const CopyLocation*, u32, u32, u32, const CopyLocation*, const void*)(list, &to, 0, 0, 0, &from, 0);
    barrier(list, texture, kSyncCopy, kCopyAccess, kCopyDest, kSyncPixel, kReadAccess, kShaderRead);
    draw_on(list, g_rtv_start + g_now.slot * g_rtv_step);
    CALL(void, list, kListPipeline, void*)(list, pipeline);
    CALL(void, list, kListTable, u32, u64)(list, 1, g_view_gpu + view * g_view_step);
    Constants c = {g_now.seconds, (f32)kWidth / kHeight, {0, 0, 0, 0}, 0, (u32)g_now.frame};
    const u32 turn = (u32)(g_now.frame + id * 8) % 64;
    const f32 left = -0.9625f + 0.17f * (f32)id, bottom = -0.93f + 0.004f * (f32)(turn < 32 ? turn : 64 - turn);
    draw_quad(list, &c, left, bottom, left + 0.15f, bottom + 0.2666667f, 0);
    end(list);
}

static void job_done(Job* j, u32 id, u32 thread) {
    AcquireSRWLockExclusive(&g_lock);
    ++g_jobs_of[thread];
    ReleaseSRWLockExclusive(&g_lock);
    for (u32 i = 0; i < 4; ++i) j->note[i] = (g_now.frame + 1) * 4 + i + id;
    j->ready = g_now.frame + 1;
    if (__sync_sub_and_fetch(&g_left, 1) == 0) SetEvent(g_jobs_done);
}

// ---- load: a sea of dots, a draw each, in lists that the jobs record, three each. A draw has constants and a table of its own as the
// retail title's have, and one in sixteen another pipeline: made by its route (device slot 57) or by the PC's.
static struct { void *list, *allocator[kFrames]; } g_field[kFields];
static void *g_dot[kDots], *g_dot_texels[2], *g_dot_pipeline;

static f32 wave(f32 turns) {  // near sin(2 pi turns)
    turns -= (f32)(i32)turns;
    if (turns < 0) turns += 1;
    const f32 x = turns < 0.5f ? turns : turns - 0.5f, y = 16 * x * (0.5f - x);
    return turns < 0.5f ? y : -y;
}

// Soft round dots from the colours of a sunset, the deep ones first.
static void make_dots(void) {
    static const u8 colour[kDots][3] = {{58, 28, 130}, {104, 36, 160}, {160, 44, 160}, {214, 58, 140}, {246, 88, 110}, {255, 128, 84}, {255, 176, 92}, {255, 226, 160}};
    const SrvDesc srv = {kRgba8, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    u8* pixels[2];
    for (u32 i = 0; i < 2; ++i) g_dot_texels[i] = make_upload(i, 1, &pixels[i]);
    for (u32 i = 0; i < kDots; ++i) {
        u32* const texels = (u32*)(pixels[i / 4] + i % 4 / 2 * kTile * kPitch + i % 2 * 512);
        for (u32 y = 0; y < kTile; ++y)
            for (u32 x = 0; x < kTile; ++x) {
                const f32 dx = ((f32)x - 15.5f) / 15.5f, dy = ((f32)y - 15.5f) / 15.5f, far = dx * dx + dy * dy;
                const f32 edge = far < 1 ? 1 - far : 0;
                texels[y * kPitch / 4 + x] = (u32)(255 * edge) << 24 | (u32)colour[i][2] << 16 | (u32)colour[i][1] << 8 | colour[i][0];
            }
        g_dot[i] = make_texture(kRgba8, kTile, kTile, 0, 0, kStepTexture);
        CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_dot[i], &srv, g_view_cpu + (kSrvDots + i) * g_view_step);
    }
    for (u32 i = 0; i < kFields; ++i) g_field[i].list = make_list(0, g_field[i].allocator);
    g_dot_pipeline = make_native_pipeline(kQuadVsDigest, kQuadPsDigest);
    say("lists of the load made: ", kFields, 10);
}
static void copy_dots(void* list) {
    for (u32 i = 0; i < kDots; ++i) {
        barrier(list, g_dot[i], kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCopy, kCopyAccess, kCopyDest);
        const CopyLocation to = {g_dot[i], 0, {{0}}}, from = {g_dot_texels[i / 4], 1, {{i % 4 / 2 * kTile * kPitch + i % 2 * 512, kRgba8, kTile, kTile, 1, kPitch}}};
        CALL(void, list, kListCopyTexture, const CopyLocation*, u32, u32, u32, const CopyLocation*, const void*)(list, &to, 0, 0, 0, &from, 0);
        barrier(list, g_dot[i], kSyncCopy, kCopyAccess, kCopyDest, kSyncPixel, kReadAccess, kShaderRead);
    }
}

// ---- world: what the lists of the load change in memory besides. The heap's first 11 MiB are views, the rest holds constants, as the retail
// title's does; its pages apart hold what the views name.
static u8 *g_constants, *g_apart[kApart];

static void make_world(void) {
    g_constants = (u8*)g_view_cpu + kWorldViews;
    for (u64 i = 0; i < (kWorldHeap - kWorldViews) / 4; ++i) ((f32*)g_constants)[i] = (f32)(i % 977) * 0.013f - 4;
    const ResourceDesc all = {1, 0, kWorldHeap - kWorldViews, 1, 1, 1, 0, 1, 0, 1, 0};
    void* made = 0;
    i32 hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(
        g_device, g_constants, &all, (u32)kAnyLayout, 0, &kResource, &made);
    need(hr >= 0 && made, kStepTexture, "a buffer over the constants (device slot 133)", hr);
    for (u32 i = 0; i < kApart; ++i) {
        static u64 pages[kPagesApart], turned[kPagesApart];
        u64 count = kPagesApart;
        need(XMemAllocatePhysicalPages(0, &count, pages) && count == kPagesApart, kStepTexture, "XMemAllocatePhysicalPages", (i32)i);
        for (u32 p = 0; p < kPagesApart; ++p) turned[p] = pages[kPagesApart - 1 - p];
        void* const window = XMemVirtualAlloc(0, kPagesApart * kTilePage, 0x20402000, 1, 4);
        need(window && XMemMapPhysicalPages(window, kPagesApart, turned), kStepTexture, "XMemMapPhysicalPages", (i32)i);
        const ResourceDesc desc = {1, 0, kPagesApart * kTilePage, 1, 1, 1, 0, 1, 0, 1, 0};
        hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(
            g_device, window, &desc, (u32)kAnyLayout, 0, &kResource, &made);
        need(hr >= 0 && made, kStepTexture, "a buffer on pages apart (device slot 133)", hr);
        g_apart[i] = window;
    }
    say("the world's memory made", 0, 0);
}

// The constants of a list, most of them others than the last time, and views of the pages apart: {address, its rest and the stride, how many,
// where the parts come from and the format}.
static void change_world(u32 id) {
    const u64 turn = g_now.frame * kFields + id, lists = (kWorldHeap - kWorldViews) / kOfAList;
    f32* const to = (f32*)(g_constants + turn % lists * kOfAList);
    const f32 t = g_now.seconds;
    for (u32 i = 0; i < kOfAList / 64; ++i) {  // a matrix, or as good as
        const f32 a = (f32)(i % 359) * 0.0175f + t, b = (f32)(i % 83) * 0.03f - 1;
        const f32 m[16] = {1 - a * a * 0.5f, a, b, 0, -a, 1 - a * a * 0.5f, a * b, 0, b, -b, 1, 0, 1000 + a, 2000 + b, 3 * a, 1};
        for (u32 k = 0; k < 16; ++k) to[i * 16 + k] = m[k];
    }
    const u64 first = kViews + turn * kViewsOfAList % (kWorldViews / kViewBytes - kViews - kViewsOfAList);
    for (u32 i = 0; i < kViewsOfAList; ++i) {
        const u64 at = (u64)g_apart[i % kApart] + (turn * 7919 + i * 131) * 256 % ((kPagesApart - 1) * kTilePage);
        const u32 view[8] = {(u32)at, (u32)(at >> 32) | 16u << 16, 64, 0x01000FAC | 77u << 12, 0, 0, 0, 0};
        for (u32 k = 0; k < 8; ++k) ((u32*)(g_view_cpu + (first + i) * kViewBytes))[k] = view[k];
    }
    for (u32 i = 0; i < 64; ++i) g_apart[id % kApart][(turn * 4099 + i * 65536) % (kPagesApart * kTilePage)] = (u8)turn;
}

// ---- rhythm: world, handed over as the retail title does it: a list at a time over the whole of a frame, between work of the thread that
// hands them over, and what a list reads is written right before. Four times a frame the second queue does something after the first one's
// work so far, and the first goes on after that.
static struct { void *list, *allocator[kFrames], *texture; } g_hop[kHops];
static void *g_there, *g_back;  // fences: the first queue's, the second's
static volatile f32 g_thought;

static void make_rhythm(void) {
    i32 hr = CALL(i32, g_device, kDevFence, u64, u32, const Guid*, void**)(g_device, 0, 0, &kFence, &g_there);
    need(hr >= 0 && g_there, kStepFence, "CreateFence", hr);
    hr = CALL(i32, g_device, kDevFence, u64, u32, const Guid*, void**)(g_device, 0, 0, &kFence, &g_back);
    need(hr >= 0 && g_back, kStepFence, "CreateFence", hr);
    const UavDesc uav = {kRgba8, 4, {{0, 0}}};
    for (u32 i = 0; i < kHops; ++i) {
        g_hop[i].list = make_list(2, g_hop[i].allocator);
        g_hop[i].texture = make_texture(kRgba8, 256, 256, 4, 0, kStepCompute);
        CALL(void, g_device, kDevUav, void*, void*, const UavDesc*, u64)(g_device, g_hop[i].texture, 0, &uav, g_view_cpu + (kUavHops + i) * g_view_step);
    }
}
static void think(void) {  // the same amount every time: how long it takes says what the processor had to spare
    f32 sum = g_thought;
    for (u32 i = 0; i < 120000; ++i) sum += wave((f32)i * 0.37f + sum * 0.001f);
    g_thought = sum;
}
static void hop(u32 i) {
    const u64 value = g_now.frame * kHops + i + 1;
    begin(g_hop[i].list, g_hop[i].allocator[g_now.slot]);
    barrier(g_hop[i].list, g_hop[i].texture, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCompute, kUnorderedAccess, kUnordered);
    CALL(void, g_hop[i].list, kListComputeRoot, void*)(g_hop[i].list, g_root);
    CALL(void, g_hop[i].list, kListPipeline, void*)(g_hop[i].list, g_waves_pipeline);
    CALL(void, g_hop[i].list, kListComputeTable, u32, u64)(g_hop[i].list, 2, g_view_gpu + (kUavHops + i) * g_view_step);
    const Constants c = {g_now.seconds, 1, {0, 0, 0, 0}, 0, (u32)g_now.frame};
    CALL(void, g_hop[i].list, kListComputeConstants, u32, u32, const void*, u32)(g_hop[i].list, 0, 8, &c, 0);
    CALL(void, g_hop[i].list, kListDispatch, u32, u32, u32)(g_hop[i].list, 32, 32, 1);
    end(g_hop[i].list);
    i32 hr = CALL(i32, g_queue, kQueueSignal, void*, u64)(g_queue, g_there, value);
    need(hr >= 0, kStepThreads, "Signal (queue slot 16)", hr);
    hr = CALL(i32, g_waves_queue, kQueueWait, void*, u64)(g_waves_queue, g_there, value);
    need(hr >= 0, kStepThreads, "Wait (queue slot 17)", hr);
    CALL(void, g_waves_queue, kQueueExecute, u32, void* const*)(g_waves_queue, 1, &g_hop[i].list);
    hr = CALL(i32, g_waves_queue, kQueueSignal, void*, u64)(g_waves_queue, g_back, value);
    need(hr >= 0, kStepThreads, "Signal (queue slot 16)", hr);
    hr = CALL(i32, g_queue, kQueueWait, void*, u64)(g_queue, g_back, value);
    need(hr >= 0, kStepThreads, "Wait (queue slot 17)", hr);
}

// Two rows of the sea, the farthest first. Row and column stand on a plane under the eye; the height of the waves gives the colour.
static void record_field(u32 id) {
    void* const list = g_field[id].list;
    if (g_constants && !g_there) change_world(id);
    begin(list, g_field[id].allocator[g_now.slot]);
    draw_on(list, g_rtv_start + g_now.slot * g_rtv_step);
    Constants c = {g_now.seconds, (f32)kWidth / kHeight, {0, 0, 0, 0}, 0, (u32)g_now.frame};
    const f32 t = g_now.seconds;
    for (u32 n = 0; n < kRowsOfField * kColumns; ++n) {
        const f32 row = (f32)((kFields - 1 - id) * kRowsOfField + (kRowsOfField - 1 - n / kColumns)), away = 1.7f + 0.16f * row;
        const f32 side = ((f32)(n % kColumns) - 0.5f * (kColumns - 1)) * 0.085f;
        const f32 height = 0.5f * wave(0.21f * side + 0.16f * t + 0.05f * away) + 0.5f * wave(0.33f * away - 0.23f * t + 0.09f * side);
        const f32 x = side / away * 1.45f, y = 0.16f - (1.75f - 0.42f * height) / away, size = 0.036f / away * (1.35f + 0.5f * height);
        const u32 look = (u32)((height + 1) * 0.5f * kDots), dot = look < kDots ? look : kDots - 1;
        if (n % 16 == 0) CALL(void, list, kListPipeline, void*)(list, n / 16 % 2 ? g_quad : g_dot_pipeline);
        CALL(void, list, kListTable, u32, u64)(list, 1, g_view_gpu + (kSrvDots + dot) * g_view_step);
        draw_quad(list, &c, x - size, y - size * c.aspect, x + size, y + size * c.aspect, 0);
    }
    end(list);
}

static void do_job(u32 id, u32 thread) {
    Job* const j = &g_job[id];
    if (g_dot_pipeline) {
        for (u32 i = 0; i < kFields / kJobs; ++i) record_field(id * (kFields / kJobs) + i);
        return job_done(j, id, thread);
    }
    const u32 slot = g_now.slot, view = kSrvTiles + slot * kJobs + id;
    if (!j->list) {
        j->pipeline = make_pipeline(&kQuadVs, &kQuadPs, 1);
        j->list = make_list(0, j->allocator);
    }
    if (!j->upload[slot]) j->upload[slot] = make_upload(id + slot, 1, &j->pixels[slot]);
    if (j->texture[slot]) CALL0(u32, j->texture[slot], kRelease);  // the frame that drew it is done
    j->texture[slot] = make_texture(kRgba8, kTile, kTile, 0, 0, kStepThreads);
    const SrvDesc srv = {kRgba8, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, j->texture[slot], &srv, g_view_cpu + view * g_view_step);
    paint_tile(j->pixels[slot], id, thread);
    record_tile(j->list, j->allocator[slot], j->pipeline, j->texture[slot], j->upload[slot], 0, view, id);
    job_done(j, id, thread);
}

static void take_jobs(u32 thread) {
    for (i32 id; (id = __sync_fetch_and_add(&g_next, 1)) < kJobs;) do_job((u32)id, thread);
}
static u32 worker(void* argument) {
    for (;;) {
        WaitForSingleObject(g_work, 0xFFFFFFFF);
        take_jobs((u32)(u64)argument);
    }
}

static void make_threads(void) {
    const u32 desc[8] = {2, 0, 0, 0, 0, 0, 0, 0};
    const i32 hr = CALL(i32, g_device, kDevQueueX, const u32*, const Guid*, void**)(g_device, desc, &kQueue, &g_waves_queue);
    need(hr >= 0 && g_waves_queue, kStepThreads, "CreateCommandQueueX (device slot 48)", hr);
    g_waves_list = make_list(2, g_waves_allocator);
    g_end_list = make_list(0, g_end_allocator);
    g_values = XMemVirtualAlloc(0, 0x10000, 0x3000, 1, 4);
    g_work = CreateSemaphoreW(0, 0, 0x7FFFFFFF, 0);
    g_jobs_done = CreateEventA(0, 0, 0, 0);
    need(g_values && g_work && g_jobs_done, kStepThreads, "memory, a semaphore and an event", 0);
    for (u32 i = 0; i < kWorkers; ++i) need(CreateThread(0, 0x20000, worker, (void*)(u64)i, 0, 0) != 0, kStepThreads, "CreateThread", (i32)i);
    say("threads started: ", kWorkers, 10);
}

// Polls a value that another thread or the GPU raises.
static void wait_for(const volatile u64* at, u64 value, const char* what) {
    const u64 began = GetTickCount64();
    for (u32 turn = 1; *at < value; ++turn) {
        __builtin_ia32_pause();
        if (turn % 256) continue;
        SwitchToThread();
        need(GetTickCount64() - began < 20000, kStepWait, what, (i32)*at);
    }
}

static void do_jobs(u64 frame, u32 slot, f32 seconds) {
    g_now.frame = frame;
    g_now.slot = slot;
    g_now.seconds = seconds;
    g_left = kJobs;
    g_next = 0;  // the jobs can be taken from here on
    ReleaseSemaphore(g_work, kWorkers, 0);
    take_jobs(kWorkers);
    for (u32 id = 0; id < kJobs; ++id) {
        const Job* const j = &g_job[id];
        wait_for(&j->ready, frame + 1, "a job was not done in 20 s");
        for (u32 i = 0; i < 4; ++i) need(j->note[i] == (frame + 1) * 4 + i + id, kStepOrder, "a job said ready before its results were there", (i32)i);
    }
    need(WaitForSingleObject(g_jobs_done, 20000) == 0, kStepThreads, "the event of the last job", 0);
}

static void submit_threads(u64 frame, u32 slot, f32 seconds) {
    Constants c = {seconds, (f32)kWidth / kHeight, {0, 0, 0, 0}, 0, (u32)frame};
    begin(g_waves_list, g_waves_allocator[slot]);
    CALL(void, g_waves_list, kListWait64, volatile u64*, u32, u64, u32)(g_waves_list, &g_values[kBegun], kAtLeast, frame + 1, 0);
    dispatch_waves(g_waves_list, &c, g_dot_pipeline != 0);
    CALL(void, g_waves_list, kListWrite64, volatile u64*, u64, u32, u32)(g_waves_list, &g_values[kComputed], frame + 1, 0, 0);
    end(g_waves_list);
    CALL(void, g_waves_queue, kQueueExecute, u32, void* const*)(g_waves_queue, 1, &g_waves_list);  // waits for the lists below

    begin(g_end_list, g_end_allocator[slot]);
    barrier(g_end_list, g_target[slot], kSyncTarget, kTargetAccess, kRenderTarget, kSyncNone, kNoAccess, kCommon);
    CALL(void, g_end_list, kListWrite32, volatile u64*, u32, u32, u32)(g_end_list, &g_values[kDrawn], (u32)frame + 1, 0, 0);
    end(g_end_list);
    if (g_dot_pipeline) {  // each list in a submission of its own
        CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_list);
        for (u32 id = 0; id < kFields; ++id) {
            if (g_there) {
                think();
                change_world(id);
            }
            CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_field[id].list);
            if (g_there && id % (kFields / kHops) == kFields / kHops - 1) hop(id / (kFields / kHops));
        }
        CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_end_list);
        return;
    }
    void* lists[kJobs + 2] = {g_list};
    for (u32 id = 0; id < kJobs; ++id) lists[1 + id] = g_job[id].list;
    lists[kJobs + 1] = g_end_list;
    CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, kJobs + 2, lists);
}

// ---- burst: a frame handed over in many small submissions, as the retail title does. What each of them reads, a tile's texels and the
// view of the texture they go to, is written into the title's own memory right before it, over what the frame before the last had there;
// texels or a view from then show as the wrong colour.
static struct { void *list, *allocator[kFrames], *upload[kFrames], *texture[kTurns]; u8* pixels[kFrames]; } g_tile[kJobs];
enum { kAcross = kTilePage - kTile / 2 * kPitch };  // where the texels start: half of them lie on the second page

// A buffer on two pages of the title's memory that follow each other the wrong way round. An engine cannot show the GPU such pages in
// place, as it does with one page or a run of them: it has to keep a copy.
static void* make_apart(u8** pixels) {
    u64 pages[2], turned[2], count = 2;
    need(XMemAllocatePhysicalPages(0, &count, pages) && count == 2, kStepTexture, "XMemAllocatePhysicalPages", 0);
    turned[0] = pages[1];
    turned[1] = pages[0];
    void* const window = XMemVirtualAlloc(0, 2 * kTilePage, 0x20402000, 1, 4);
    need(window && XMemMapPhysicalPages(window, 2, turned), kStepTexture, "XMemMapPhysicalPages", 0);
    const ResourceDesc desc = {1, 0, 2 * kTilePage, 1, 1, 1, 0, 1, 0, 1, 0};
    void* made = 0;
    const i32 hr = CALL(i32, g_device, kDevPlacedX, void*, const ResourceDesc*, u32, const void*, const Guid*, void**)(
        g_device, window, &desc, (u32)kAnyLayout, 0, &kResource, &made);
    need(hr >= 0 && made, kStepTexture, "a buffer on pages of the title's memory (device slot 133)", hr);
    *pixels = (u8*)window + kAcross;
    return made;
}

static void make_burst(void) {
    g_end_list = make_list(0, g_end_allocator);
    const SrvDesc srv = {kRgba8, 4, 0x1688, 0, {{0, 1, 0, 0}}};
    for (u32 id = 0; id < kJobs; ++id) {
        g_tile[id].list = make_list(0, g_tile[id].allocator);
        for (u32 i = 0; i < kFrames; ++i) g_tile[id].upload[i] = make_apart(&g_tile[id].pixels[i]);
        for (u32 i = 0; i < kTurns; ++i) {
            g_tile[id].texture[i] = make_texture(kRgba8, kTile, kTile, 0, 0, kStepTexture);
            CALL(void, g_device, kDevSrv, void*, const SrvDesc*, u64)(g_device, g_tile[id].texture[i], &srv,
                                                                     g_view_cpu + (kSrvTurns + id * kTurns + i) * g_view_step);
        }
    }
    say("lists of a burst made", 0, 0);
}

static void submit_burst(u64 frame, u32 slot, f32 seconds) {
    const u32 turn = (u32)(frame % kTurns);
    g_now.frame = frame;
    g_now.slot = slot;
    g_now.seconds = seconds;
    for (u32 id = 0; id < kJobs; ++id)
        record_tile(g_tile[id].list, g_tile[id].allocator[slot], g_quad, g_tile[id].texture[turn], g_tile[id].upload[slot], kAcross,
                    kSrvTiles + slot * kJobs + id, id);
    begin(g_end_list, g_end_allocator[slot]);
    barrier(g_end_list, g_target[slot], kSyncTarget, kTargetAccess, kRenderTarget, kSyncNone, kNoAccess, kCommon);
    end(g_end_list);

    CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_list);
    for (u32 id = 0; id < kJobs; ++id) {
        paint_tile(g_tile[id].pixels[slot], (u32)(id + frame / kFrames) % kJobs, id);
        memcpy((void*)(g_view_cpu + (kSrvTiles + slot * kJobs + id) * g_view_step), (const void*)(g_view_cpu + (kSrvTurns + id * kTurns + turn) * g_view_step),
               kViewBytes);
        CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_tile[id].list);
    }
    CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_end_list);
}

static void record(u32 scene, u64 frame, u32 slot, f32 seconds) {
    begin(g_list, g_allocator[slot]);
    Constants c = {seconds, (f32)kWidth / kHeight, {0, 0, 0, 0}, 0, (u32)frame};
    if (scene & kThreads) {
        // The retail title's order: a list says first what it has begun, then waits for the results of lists that wait for that.
        CALL(void, g_list, kListWrite64, volatile u64*, u64, u32, u32)(g_list, &g_values[kBegun], frame + 1, 0, 0);
        CALL(void, g_list, kListWait64, volatile u64*, u32, u64, u32)(g_list, &g_values[kComputed], kAtLeast, frame + 1, 0);
    }
    if (scene & kTexture) {
        u8* const pixels = g_upload_pixels[slot];
        for (u32 i = 0; i < kPitch * kTextH / 4; ++i) ((u32*)pixels)[i] = 0xB0000000;
        char line[48];
        draw_text(pixels, 8, 6, "LEONIDA - FRAME TEST", 0xFFFFFFFF);
        draw_text(pixels, 8, 18, "OUR OWN CODE. NOT THE GAME.", 0xFF50C8FF);
        draw_text(pixels, 8, 34, "X86-64 WINDOWS CODE ON ARM64", 0xFFC0C0C0);
        put_number(put(line, "FRAME "), frame, 10, 6);
        draw_text(pixels, 8, 48, line, 0xFF80FF80);
        barrier(g_list, g_text, kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncCopy, kCopyAccess, kCopyDest);
        const CopyLocation to = {g_text, 0, {{0}}}, from = {g_upload[slot], 1, {{0, kRgba8, kTextW, kTextH, 1, kPitch}}};
        CALL(void, g_list, kListCopyTexture, const CopyLocation*, u32, u32, u32, const CopyLocation*, const void*)(g_list, &to, 0, 0, 0, &from, 0);
        barrier(g_list, g_text, kSyncCopy, kCopyAccess, kCopyDest, kSyncPixel, kReadAccess, kShaderRead);
    }
    if (scene & kCompute) {
        if (!(scene & kThreads)) dispatch_waves(g_list, &c, 0);  // else on the second queue
        barrier(g_list, g_waves, kSyncCompute, kUnorderedAccess, kUnordered, kSyncPixel, kReadAccess, kShaderRead);
    }
    if (scene & kLoad && !frame) copy_dots(g_list);
    if (scene & kLevels) {
        if (frame == kNextAt) arrive(kSmall, kHalf, kGreen), view_levels(g_window, 1, kSrvLevels + 5);
        if (frame == kLargestAt) arrive(kSmall + kHalf, kWhole, kOrange), view_levels(g_window, 0, kSrvLevels + 6);
        if (frame == kCopyAt) copy_piece(g_list);
    }
    const u64 target = g_rtv_start + slot * g_rtv_step;
    barrier(g_list, g_target[slot], kSyncNone, kNoAccess, (u32)kAnyLayout, kSyncTarget, kTargetAccess, kRenderTarget);
    draw_on(g_list, target);
    const u32 step = (u32)(frame / 30 % 3);  // red, green, blue: half a second each
    const f32 colour[4] = {step == 0 ? 0.8f : 0.1f, step == 1 ? 0.6f : 0.1f, step == 2 ? 0.9f : 0.1f, 1};
    CALL(void, g_list, kListClear, u64, const f32*, u32, const void*)(g_list, target, colour, 0, 0);
    if (scene & kDraw) {
        CALL(void, g_list, kListPipeline, void*)(g_list, g_background);
        CALL(void, g_list, kListConstants, u32, u32, const void*, u32)(g_list, 0, 8, &c, 0);
        CALL(void, g_list, kListDraw, u32, u32, u32, u32)(g_list, 3, 1, 0, 0);
        if (scene & kNative) {
            if (scene & kLoad) look_at(g_list, 780, 24, 341.33f, 192);
            CALL(void, g_list, kListPipeline, void*)(g_list, g_triangle);
            CALL(void, g_list, kListDraw, u32, u32, u32, u32)(g_list, 3, 1, 0, 0);
            if (scene & kLoad) look_at(g_list, 0, 0, kWidth, kHeight);
        }
        if (g_quad) {
            CALL(void, g_list, kListPipeline, void*)(g_list, g_quad);
            CALL(void, g_list, kListTable, u32, u64)(g_list, 1, g_view_gpu);
            if (scene & kTexture) draw_quad(g_list, &c, -0.9625f, 0.4f, 0.2375f, 0.933333f, kSrvText);
            if (scene & kLoad) draw_quad(g_list, &c, 0.6625f, 0.4f, 0.9625f, 0.933333f, kSrvWaves);
            else if (scene & kCompute) draw_quad(g_list, &c, 0.5f, -0.92f, 0.95f, -0.12f, kSrvWaves);
            if (scene & kLevels) {
                for (u32 i = 0; i < (frame < kCopyAt ? 3 : 4); ++i)
                    draw_quad(g_list, &c, -0.9f + 0.475f * (f32)i, -0.35f, -0.525f + 0.475f * (f32)i, 0.35f, kSrvLevels + i);
                draw_quad(g_list, &c, -0.2f, -0.95f, 0.2f, -0.45f, kSrvLevels + 4 + (frame >= kNextAt) + (frame >= kLargestAt));
            }
        }
    }
    if (!(scene & (kThreads | kBurst)))
        barrier(g_list, g_target[slot], kSyncTarget, kTargetAccess, kRenderTarget, kSyncNone, kNoAccess, kCommon);
    end(g_list);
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
                      : is(name, "compute") ? kDraw | kCompute : is(name, "threads") ? kDraw | kCompute | kThreads
                      : is(name, "levels") ? kDraw | kLevels : is(name, "burst") ? kDraw | kBurst : is(name, "load") ? kAll | kLoad
                      : is(name, "world") ? kAll | kLoad | kWorld : is(name, "rhythm") ? kAll | kLoad | kWorld | kRhythm : kAll;
    const u64 frames = number_of(line, "frames="), milliseconds = number_of(line, "seconds=") * 1000;
    say("scene ", scene, 10);
    make_device();
    make_content(scene);
    if (scene & kThreads) make_threads();
    if (scene & kLoad) make_dots();
    if (scene & kWorld) make_world();
    if (scene & kRhythm) make_rhythm();
    if (scene & kBurst) make_burst();

    i32 hr = CALL(i32, g_device, kDevInterval, void*, u32, u32, u32)(g_device, 0, 16667, 1, 0);
    need(hr >= 0, kStepInterval, "SetFrameIntervalX", hr);
    hr = CALL(i32, g_device, kDevSchedule, u32, u32, const void*, u32)(g_device, 0, 0, 0, 0);
    need(hr >= 0, kStepInterval, "ScheduleFrameEventX", hr);

    const u64 began = GetTickCount64();
    u64 frame = 0;
    for (; (!frames || frame < frames) && (!milliseconds || GetTickCount64() - began < milliseconds) && !closed(); ++frame) {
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
            if (scene & kThreads) wait_for(&g_values[kDrawn], value, "the value a list writes at its end did not come in 20 s");
        }
        const f32 seconds = (f32)(GetTickCount64() - began) / 1000.0f;
        record(scene, frame, slot, seconds);
        if (scene & kThreads) {
            do_jobs(frame, slot, seconds);
            submit_threads(frame, slot, seconds);
        } else if (scene & kBurst) {
            submit_burst(frame, slot, seconds);
        } else {
            CALL(void, g_queue, kQueueExecute, u32, void* const*)(g_queue, 1, &g_list);
        }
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
    for (u32 i = 0; (scene & kThreads) && i <= kWorkers; ++i) say(i < kWorkers ? "jobs of a thread: " : "jobs of the main thread: ", g_jobs_of[i], 10);
    say("PASSED, frames ", frame, 10);
    ExitProcess(0);
}
