#import "DevTestCases.h"

#import <GameController/GameController.h>
#import <Metal/Metal.h>
#if defined(VIA_HAVE_METALFX)  // set by ios/CMakeLists.txt for device builds: the Simulator SDK has no MetalFX headers or framework
#import <MetalFX/MetalFX.h>
#endif
#import <QuartzCore/QuartzCore.h>
#import <objc/message.h>
#import <os/log.h>

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>

#import "CodeDesk.h"
#import "CodeTextView.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "LogBuffer.h"
#import "Setup.h"
#import "Shaders.h"
#import "Theme.h"

#include "ArchiveExtract.h"
#include "GameFolder.h"
#include "GpuProbe.h"
#include "JitBridge.h"
#include "MemoryProbe.h"
#include "PythonHost.h"

#include "DevTestArchives.inc"  // kDevTestZip, kDevTestRar5: tools/ios/make_devtest_archives.py

namespace dev = via::app::dev;
using via::app::ns_of;
using via::app::std_of;

// ---- small helpers ---------------------------------------------------------------------------------------------------------

static std::string F(NSString* format, ...) NS_FORMAT_FUNCTION(1, 2);
static std::string F(NSString* format, ...) {
    va_list args;
    va_start(args, format);
    NSString* s = [[NSString alloc] initWithFormat:format arguments:args];
    va_end(args);
    return std_of(s);
}

// UIKit is main-thread only, and a check never runs there: the work goes to the main queue and the check waits for it.
static void OnMain(void (^block)(void)) {
    if (NSThread.isMainThread) block();
    else dispatch_sync(dispatch_get_main_queue(), block);
}

static std::string Bytes(uint64_t n) { return std_of([VIaTheme formatBytes:n]); }

static void AddLine(std::string& text, const std::string& line) {
    if (!text.empty()) text += '\n';
    text += line;
}

// The last `count` lines of a report, for a failure that needs its context.
static std::string TailLines(NSString* text, NSUInteger count) {
    NSArray<NSString*>* lines = [text componentsSeparatedByString:@"\n"];
    NSMutableArray<NSString*>* keep = [NSMutableArray new];
    for (NSInteger i = (NSInteger)lines.count - 1; i >= 0 && keep.count < count; --i)
        if (lines[(NSUInteger)i].length) [keep insertObject:lines[(NSUInteger)i] atIndex:0];
    return std_of([keep componentsJoinedByString:@"\n"]);
}

// The detail of a check that needs a GPU and found none: a phone without one is a failure, the Simulator on a Mac with no GPU (a CI
// machine is a virtual machine) cannot say anything.
static dev::Result NoMetalDevice() {
    if ([VIaDeviceInfo isSimulator]) return dev::skip("The Simulator found no Metal device (a Mac without a GPU, such as a virtual machine, has none).");
    return dev::fail("MTLCreateSystemDefaultDevice returned nil: this phone gave the app no GPU.");
}

// Waits for `done` for `seconds`; false when it timed out.
static bool Wait(dispatch_semaphore_t done, double seconds) {
    return dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, (int64_t)(seconds * NSEC_PER_SEC))) == 0;
}

// ---- the developer console: what the process prints and what iOS logs about it really arrive there -----------------------------

static bool ConsoleHas(via::app::LogSource source, via::app::LogLevel level, const std::string& text, double seconds) {
    for (const double end = CACurrentMediaTime() + seconds; CACurrentMediaTime() < end; usleep(100000))
        for (const via::app::LogEntry& e : VIaLogStore().newest(level, 2000, &source))
            if (e.level == level && e.text.find(text) != std::string::npos) return true;
    return false;
}

static dev::Result CheckConsole() {
    const std::string mark = "console check " + std::to_string(VIaLogNow());
    std::fprintf(stderr, "[test] %s failed on purpose\n", mark.c_str());
    std::printf("[test] %s, stdout, was skipped on purpose\n", mark.c_str());
    os_log_error(OS_LOG_DEFAULT, "%{public}s in the log of iOS, on purpose", mark.c_str());
    using via::app::LogLevel;
    using via::app::LogSource;
    if (!ConsoleHas(LogSource::Engine, LogLevel::Error, mark, 5)) return dev::fail("An error printed to stderr did not reach the console within 5 seconds.");
    if (!ConsoleHas(LogSource::Engine, LogLevel::Warning, mark, 5)) return dev::fail("A warning printed to stdout did not reach the console within 5 seconds.");
    if (!ConsoleHas(LogSource::System, LogLevel::Warning, mark, 30)) return dev::fail("An error logged through os_log did not reach the console within 30 seconds.");
    return dev::pass("An error on stderr, a warning on stdout and an os_log error all reached the console (the three test lines are in it).");
}

// ---- platform --------------------------------------------------------------------------------------------------------------

static dev::Result CheckPhone() {
    const via::app::PhoneMatch m = via::app::this_phone();
    __block NSString* line = nil;
    OnMain(^{
        line = [NSString stringWithFormat:@"%@ (%@)  ·  iOS %@  ·  %ld cores  ·  %@ memory  ·  %@", ns_of(m.name), ns_of(m.identifier),
                                          [VIaDeviceInfo systemVersion], (long)[VIaDeviceInfo cpuCores],
                                          [VIaTheme formatBytes:[VIaDeviceInfo physicalMemory]], [VIaDeviceInfo screenDescription]];
    });
    const std::string text = std_of(line);
    using via::app::Phone;
    switch (m.phone) {
        case Phone::Iphone17ProMax:
        case Phone::Iphone18ProMax: return dev::pass(text);
        case Phone::Simulator:
            return dev::info(text + "\nThe iOS Simulator: a Mac pretending to be a phone. Nothing in this report describes a phone's speed or memory.");
        case Phone::NewerIphone:
            return dev::info(text + "\nNewer than the table of phones lists (the iPhone 18 Pro Max may be this one); it is treated as a target.");
        case Phone::OtherIphone:
        case Phone::NotAnIphone: break;
    }
    return dev::info(text + "\nNot one of the two phones this port is built for (iPhone 17 Pro Max, iPhone 18 Pro Max); nothing is tuned for it.");
}

static dev::Result CheckSigning() {
    const bool simulator = [VIaDeviceInfo isSimulator];
    const auto rows = via::app::evaluate_signing(via::app::signing_facts_of_this_install(), simulator);
    std::string text;
    bool warn = false, all_ok = !rows.empty();
    for (const auto& r : rows) {
        AddLine(text, r.title + (r.detail.empty() ? "" : "  -  " + r.detail));
        warn = warn || r.level == via::app::Level::Warn;
        all_ok = all_ok && r.level == via::app::Level::Ok;
    }
    if (simulator) return dev::skip("The Simulator installs with no signature and no profile; this check is for an install on a phone.\n" + text);
    if (warn) return dev::fail(text);
    return all_ok ? dev::pass(text) : dev::info(text);
}

// ---- memory ----------------------------------------------------------------------------------------------------------------

static dev::Result CheckMemoryFit() {
    if ([VIaDeviceInfo isSimulator]) return dev::skip("The Simulator reports the Mac's memory, not what iOS lets an app hold on a phone.");
    const uint64_t may = via::app::may_hold_bytes();
    if (!may) return dev::skip("iOS did not say how much memory this app may still allocate.");
    const auto rows = via::app::evaluate_memory_fit(may);
    const via::app::Fit overall = via::app::overall_fit(rows);
    std::string text = F(@"this app may hold about %.1f GiB (resident %@ plus %@ it may still allocate)", may / double(1ull << 30),
                         ns_of(Bytes([VIaDeviceInfo residentMemory])), ns_of(Bytes([VIaDeviceInfo availableMemory])));
    for (const auto& r : rows) AddLine(text, r.title + ": " + via::app::fit_name(r.fit) + "  -  " + r.detail);
    switch (overall) {
        case via::app::Fit::Fits: return dev::pass(text);
        case via::app::Fit::TooSmall: return dev::fail(text);
        case via::app::Fit::Tight:
        case via::app::Fit::Unknown: break;
    }
    return dev::info(text);
}

// The three things the engine's fixed address layout needs from the process, found by asking for them (MemoryProbe.h).
static dev::Result CheckAddressSpace() {
    std::string text;
    bool refused = false;
    for (const auto& r : via::app::run_memory_probe()) {
        if (r.key != "reserve_max" && r.key != "hint_5g" && r.key != "hint_below_4g" && r.key != "code_signing") continue;
        AddLine(text, r.title + ": " + r.detail);
        if (r.key != "code_signing" && r.status == via::app::ProbeStatus::Refused) refused = true;
    }
    // The Simulator is a process of the Mac, with the Mac's address space: what it grants says nothing about a phone, so a refusal here is
    // not a failure of anything this port needs (the phone gives the answer that counts).
    if ([VIaDeviceInfo isSimulator])
        return dev::skip("The Simulator is a process of the Mac: its address space says nothing about a phone's, so this check is for a phone (what the Simulator answered is in the report).\n" + text);
    return refused ? dev::fail(text) : dev::pass(text);
}

// ---- engine ----------------------------------------------------------------------------------------------------------------

static dev::Result CheckJit() {
    const via::app::JitAdvice a = [VIaJit advice];
    std::string text = a.headline;
    if (!a.detail.empty()) text += "\n" + a.detail;
    switch (a.health) {
        case via::app::JitHealth::Ready: return dev::pass(text);
        case via::app::JitHealth::Unavailable: return dev::skip(text);
        case via::app::JitHealth::Needs:
        case via::app::JitHealth::Waiting:
        case via::app::JitHealth::Failed: break;
    }
    return dev::fail(text + "\nThe Setup page has the button for it (Enable JIT); run the tests again once JIT is fine there.");
}

static dev::Result CheckEngineSelfTest() {
    if (![VIaEngineBridge selfTestAvailable]) return dev::skip("This build has no engine (the launcher-only IPA); the IPA with the engine has it.");
    if (![VIaEngineBridge jitAvailable])
        return dev::skip("The engine's code memory is not ready (see the JIT check). Starting the self-test without it ends the app on a phone with TXM.");
    __block NSString* report = nil;
    __block int status = -1;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [VIaEngineBridge runSelfTest:^(NSString* r, int s) {
        report = r;
        status = s;
        dispatch_semaphore_signal(done);
    }];
    if (!Wait(done, 120)) return dev::fail("The engine self-test did not finish within 120 seconds.");
    NSString* line = via::app::self_test_result_line(report) ?: @"the report has no result line";
    if (status == 0 && via::app::self_test_passed(report)) return dev::pass(std_of(line) + "\nReal x86-64 machine code ran through FEXCore in this app.");
    return dev::fail(std_of(line) + "\n" + TailLines(report, 12));
}

// The GPU adds its index to every 32-bit word of `memory`, in place. Says what went wrong, or nothing.
static std::string AddOnGpu(id<MTLDevice> device, void* memory, uint64_t bytes) {
    NSError* error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:@"kernel void add(device uint* words [[buffer(0)]], uint i [[thread_position_in_grid]]) { words[i] += i; }"
                                                  options:nil
                                                    error:&error];
    id<MTLFunction> function = [library newFunctionWithName:@"add"];
    id<MTLComputePipelineState> pipeline = function ? [device newComputePipelineStateWithFunction:function error:&error] : nil;
    if (!pipeline) return F(@"no pipeline from the kernel: %@", error.localizedDescription ?: @"no message");
    id<MTLBuffer> buffer = [device newBufferWithBytesNoCopy:memory length:bytes options:MTLResourceStorageModeShared deallocator:nil];
    if (!buffer) return "Metal made no buffer over it.";
    id<MTLCommandBuffer> commands = [[device newCommandQueue] commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:buffer offset:0 atIndex:0];
    [encoder dispatchThreads:MTLSizeMake(bytes / 4, 1, 1)
        threadsPerThreadgroup:MTLSizeMake(std::min<NSUInteger>(pipeline.maxTotalThreadsPerThreadgroup, 256), 1, 1)];
    [encoder endEncoding];
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
        dispatch_semaphore_signal(done);
    }];
    [commands commit];
    if (!Wait(done, 20)) return "the GPU did not finish within 20 seconds";
    return commands.error ? F(@"the GPU reported an error: %@", commands.error.localizedDescription) : "";
}

// The engine keeps the title's memory in a file (include/gta6rt/file_memory.hpp) for two things that have to be true of this phone: its
// kernel leaves such memory out of the footprint, and the GPU reads and writes it where it lies.
static dev::Result CheckFileMemory() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return NoMetalDevice();
    constexpr uint64_t kBytes = 128ull << 20;
    std::string gpu;
    uint64_t wrong = 0;
    const via::app::FileMemoryCost cost = via::app::measure_file_memory(std_of(NSTemporaryDirectory()), kBytes, [&](void* memory) {
        gpu = AddOnGpu(device, memory, kBytes);
        const uint32_t* words = static_cast<const uint32_t*>(memory);
        for (uint32_t i = 0; i < kBytes / 4; ++i) wrong += words[i] != 0x01010101u + i;
    });
    if (!cost.error.empty()) return dev::fail("No memory in a file: " + cost.error);
    const auto grew = [](int64_t bytes) { return Bytes((uint64_t)std::max<int64_t>(bytes, 0)); };
    std::string text = F(@"%@ written  ·  the app's footprint grew by %@ as ordinary memory, by %@ as a file, by %@ with the GPU working in the file", ns_of(Bytes(kBytes)),
                         ns_of(grew(cost.ordinary)), ns_of(grew(cost.file)), ns_of(grew(cost.file_in_use)));
    if (!gpu.empty()) return dev::fail(text + "\nThe GPU cannot work in the file: " + gpu);
    if (wrong) return dev::fail(text + F(@"\n%llu of the numbers the GPU wrote into the file are wrong.", wrong));
    AddLine(text, "Every number the GPU wrote into the file is right.");
    if ([VIaDeviceInfo isSimulator]) return dev::info(text + "\nThe Simulator runs on the Mac's kernel: a phone gives its own answer.");
    if (cost.file_in_use > (int64_t)kBytes / 2) return dev::fail(text + "\niOS counts the file like ordinary memory: the game gets no more room from it.");
    return dev::pass(text);
}

// ---- graphics --------------------------------------------------------------------------------------------------------------

static dev::Result CheckMetalDevice() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return NoMetalDevice();
    struct Family {
        MTLGPUFamily family;
        const char* name;
    };
    const Family families[] = {{MTLGPUFamilyApple7, "Apple7"}, {MTLGPUFamilyApple8, "Apple8"}, {MTLGPUFamilyApple9, "Apple9"},
                               {(MTLGPUFamily)1010, "Apple10"}};  // 1010 is Apple10 (iOS 26): older systems answer NO
    const char* highest = "none of Apple7 and newer";
    for (const Family& f : families)
        if ([device supportsFamily:f.family]) highest = f.name;
    const MTLSize tg = device.maxThreadsPerThreadgroup;
    std::string text = F(@"%@  ·  highest GPU family %@", device.name, ns_of(highest));
    AddLine(text, F(@"unified memory: %@  ·  largest buffer %@  ·  GPU memory in use %@", device.hasUnifiedMemory ? @"yes" : @"no",
                    ns_of(Bytes(device.maxBufferLength)), ns_of(Bytes(device.currentAllocatedSize))));
    AddLine(text, F(@"max threads per threadgroup %lu x %lu x %lu  ·  ray tracing %@  ·  BC textures %@", (unsigned long)tg.width,
                    (unsigned long)tg.height, (unsigned long)tg.depth, device.supportsRaytracing ? @"yes" : @"no",
                    device.supportsBCTextureCompression ? @"yes" : @"no"));
    return dev::pass(text);
}

// A kernel compiled from source on the phone, run over a million floats, and every result compared with the CPU's.
static dev::Result CheckMetalCompute() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return NoMetalDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    if (!queue) return dev::fail("The device gave no command queue.");
    NSString* source = @"#include <metal_stdlib>\n"
                        "using namespace metal;\n"
                        "kernel void scale_add(device const float* in [[buffer(0)]], device float* out [[buffer(1)]],\n"
                        "                      constant float& k [[buffer(2)]], uint i [[thread_position_in_grid]]) {\n"
                        "    out[i] = in[i] * k + 1.0f;\n"
                        "}\n";
    const CFTimeInterval started = CACurrentMediaTime();
    NSError* error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:source options:nil error:&error];
    if (!library) return dev::fail(F(@"The Metal compiler refused the kernel: %@", error.localizedDescription ?: @"no message"));
    id<MTLFunction> function = [library newFunctionWithName:@"scale_add"];
    id<MTLComputePipelineState> pipeline = function ? [device newComputePipelineStateWithFunction:function error:&error] : nil;
    if (!pipeline) return dev::fail(F(@"No compute pipeline from the kernel: %@", error.localizedDescription ?: @"no message"));
    const double compile_ms = (CACurrentMediaTime() - started) * 1000.0;

    const NSUInteger n = 1u << 20;
    id<MTLBuffer> in = [device newBufferWithLength:n * sizeof(float) options:MTLResourceStorageModeShared];
    id<MTLBuffer> out = [device newBufferWithLength:n * sizeof(float) options:MTLResourceStorageModeShared];
    if (!in || !out) return dev::fail("The device gave no buffers of 4 MiB.");
    float* input = static_cast<float*>(in.contents);
    for (NSUInteger i = 0; i < n; ++i) input[i] = static_cast<float>(i % 1024);
    std::memset(out.contents, 0, n * sizeof(float));
    const float k = 2.0f;

    __block NSString* gpuError = nil;
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    id<MTLCommandBuffer> commands = [queue commandBuffer];
    id<MTLComputeCommandEncoder> encoder = [commands computeCommandEncoder];
    [encoder setComputePipelineState:pipeline];
    [encoder setBuffer:in offset:0 atIndex:0];
    [encoder setBuffer:out offset:0 atIndex:1];
    [encoder setBytes:&k length:sizeof k atIndex:2];
    const NSUInteger group = std::min<NSUInteger>(pipeline.maxTotalThreadsPerThreadgroup, 256);
    [encoder dispatchThreads:MTLSizeMake(n, 1, 1) threadsPerThreadgroup:MTLSizeMake(group, 1, 1)];
    [encoder endEncoding];
    [commands addCompletedHandler:^(id<MTLCommandBuffer> finished) {
        if (finished.error) gpuError = finished.error.localizedDescription;
        dispatch_semaphore_signal(done);
    }];
    const CFTimeInterval submitted = CACurrentMediaTime();
    [commands commit];
    if (!Wait(done, 10)) return dev::fail("The GPU did not finish a million-float kernel within 10 seconds.");
    const double wall_ms = (CACurrentMediaTime() - submitted) * 1000.0;
    if (gpuError) return dev::fail(F(@"The GPU reported an error: %@", gpuError));

    const float* result = static_cast<const float*>(out.contents);
    NSUInteger wrong = 0;
    for (NSUInteger i = 0; i < n; ++i)
        if (result[i] != input[i] * k + 1.0f) ++wrong;
    const double gpu_ms = (commands.GPUEndTime - commands.GPUStartTime) * 1000.0;
    if (wrong) return dev::fail(F(@"%lu of %lu results are wrong (the first is %g, it should be %g).", (unsigned long)wrong, (unsigned long)n, result[0], input[0] * k + 1.0f));
    return dev::pass(F(@"%lu floats, every result equals the CPU's  ·  compiled on the phone in %.0f ms, GPU time %.2f ms, submit to done %.1f ms", (unsigned long)n, compile_ms,
                       gpu_ms, wall_ms));
}

#if defined(VIA_HAVE_METALFX)
// Whether a class of MetalFX that this build has no header for (it came with a newer iOS) exists here and supports the device.
static bool DynamicSupportsDevice(NSString* className, id<MTLDevice> device, bool* exists) {
    Class cls = NSClassFromString(className);
    *exists = cls != nil;
    if (!cls || ![cls respondsToSelector:@selector(supportsDevice:)]) return false;
    return ((BOOL(*)(id, SEL, id))objc_msgSend)(cls, @selector(supportsDevice:), device);
}

// MetalFX, the upscalers Apple ships with the OS: which of them this phone supports, and the spatial one run for real: a 1280 x 720
// picture scaled to the screen's pixels, timed on the GPU and checked.
static dev::Result CheckMetalFX() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return NoMetalDevice();
    const bool spatial = [MTLFXSpatialScalerDescriptor supportsDevice:device];
    const bool temporal = [MTLFXTemporalScalerDescriptor supportsDevice:device];
    bool interpolator_class = false;
    const bool interpolation = DynamicSupportsDevice(@"MTLFXFrameInterpolatorDescriptor", device, &interpolator_class);
    std::string text = F(@"spatial upscaler: %@  ·  temporal upscaler: %@  ·  frame interpolation: %@", spatial ? @"supported" : @"not supported",
                         temporal ? @"supported" : @"not supported",
                         interpolation ? @"supported" : (interpolator_class ? @"not supported" : @"not in this iOS"));
    if (!spatial) return dev::skip(text + "\nThe spatial upscaler is not available on this device, so it was not run.");

    __block CGSize pixels = CGSizeZero;
    OnMain(^{ pixels = [VIaDeviceInfo nativePixelSize]; });
    const NSUInteger in_w = 1280, in_h = 720;
    const NSUInteger out_w = (NSUInteger)std::max(pixels.width, pixels.height), out_h = (NSUInteger)std::min(pixels.width, pixels.height);
    MTLFXSpatialScalerDescriptor* descriptor = [MTLFXSpatialScalerDescriptor new];
    descriptor.colorTextureFormat = MTLPixelFormatRGBA8Unorm;
    descriptor.outputTextureFormat = MTLPixelFormatRGBA8Unorm;
    descriptor.inputWidth = in_w;
    descriptor.inputHeight = in_h;
    descriptor.outputWidth = out_w;
    descriptor.outputHeight = out_h;
    descriptor.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
    id<MTLFXSpatialScaler> scaler = [descriptor newSpatialScalerWithDevice:device];
    if (!scaler) return dev::fail(text + "\nThe device reports support, but it made no spatial scaler.");

    MTLTextureDescriptor* input_desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:in_w height:in_h mipmapped:NO];
    input_desc.storageMode = MTLStorageModeShared;
    input_desc.usage = scaler.colorTextureUsage | MTLTextureUsageShaderRead;
    MTLTextureDescriptor* output_desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:out_w height:out_h mipmapped:NO];
    output_desc.storageMode = MTLStorageModeShared;
    output_desc.usage = scaler.outputTextureUsage | MTLTextureUsageRenderTarget;
    id<MTLTexture> input = [device newTextureWithDescriptor:input_desc];
    id<MTLTexture> output = [device newTextureWithDescriptor:output_desc];
    if (!input || !output) return dev::fail(F(@"%@\nNo textures for %lu x %lu to %lu x %lu.", ns_of(text), (unsigned long)in_w, (unsigned long)in_h, (unsigned long)out_w, (unsigned long)out_h));

    // A picture with a gradient in red and green and a blue checkerboard: after scaling, red must still grow from left to right.
    std::vector<uint8_t> pixels_in(in_w * in_h * 4);
    for (NSUInteger y = 0; y < in_h; ++y)
        for (NSUInteger x = 0; x < in_w; ++x) {
            uint8_t* p = &pixels_in[(y * in_w + x) * 4];
            p[0] = static_cast<uint8_t>(x * 255 / (in_w - 1));
            p[1] = static_cast<uint8_t>(y * 255 / (in_h - 1));
            p[2] = (((x / 16) + (y / 16)) & 1) ? 255 : 0;
            p[3] = 255;
        }
    [input replaceRegion:MTLRegionMake2D(0, 0, in_w, in_h) mipmapLevel:0 withBytes:pixels_in.data() bytesPerRow:in_w * 4];
    scaler.colorTexture = input;
    scaler.outputTexture = output;
    scaler.inputContentWidth = in_w;
    scaler.inputContentHeight = in_h;

    id<MTLCommandQueue> queue = [device newCommandQueue];
    std::vector<double> times;
    for (int run = 0; run < 31; ++run) {  // the first run warms the scaler up and is not counted
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        [scaler encodeToCommandBuffer:commands];
        __block NSString* failure = nil;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        [commands addCompletedHandler:^(id<MTLCommandBuffer> finished) {
            if (finished.error) failure = finished.error.localizedDescription;
            dispatch_semaphore_signal(done);
        }];
        [commands commit];
        if (!Wait(done, 10)) return dev::fail(text + "\nThe GPU did not finish a scaling pass within 10 seconds.");
        if (failure) return dev::fail(F(@"%@\nThe GPU reported an error: %@", ns_of(text), failure));
        if (run) times.push_back((commands.GPUEndTime - commands.GPUStartTime) * 1000.0);
    }
    std::sort(times.begin(), times.end());

    // Five points along the middle row of the output: red must not fall, alpha stays opaque, and the picture is not one flat colour.
    uint8_t samples[5][4];
    bool grows = true, opaque = true;
    std::vector<uint8_t> distinct;
    for (int i = 0; i < 5; ++i) {
        const NSUInteger x = (out_w - 1) * (NSUInteger)i / 4;
        [output getBytes:samples[i] bytesPerRow:out_w * 4 fromRegion:MTLRegionMake2D(x, out_h / 2, 1, 1) mipmapLevel:0];
        opaque = opaque && samples[i][3] == 255;
        if (i && samples[i][0] + 2 < samples[i - 1][0]) grows = false;
        if (std::find(distinct.begin(), distinct.end(), samples[i][0]) == distinct.end()) distinct.push_back(samples[i][0]);
    }
    const bool alive = distinct.size() >= 4 && samples[4][0] > samples[0][0] + 100;
    const std::string run = F(@"%lu x %lu to %lu x %lu: median %.2f ms on the GPU (fastest %.2f, slowest %.2f) over 30 runs", (unsigned long)in_w, (unsigned long)in_h,
                              (unsigned long)out_w, (unsigned long)out_h, times[times.size() / 2], times.front(), times.back());
    if (!(grows && opaque && alive))
        return dev::fail(text + "\n" + run + F(@"\nThe output is not the scaled picture: red along the middle row %d, %d, %d, %d, %d, alpha %@.", samples[0][0], samples[1][0], samples[2][0],
                                               samples[3][0], samples[4][0], opaque ? @"opaque" : @"not opaque"));
    return dev::pass(text + "\n" + run + "\nThe output was read back and checked: red grows from left to right across the scaled picture.");
}
#else
// A build for the iOS Simulator: its SDK has no MetalFX, so nothing could be asked. The IPA for a phone is built against the phone's SDK.
static dev::Result CheckMetalFX() {
    return dev::skip("This build is for the iOS Simulator, whose SDK has no MetalFX, so the upscalers were not asked. The IPA for a phone is built against the phone's SDK and runs this check.");
}
#endif

// What the bundled Vulkan-on-Metal driver says about this phone (the layer the title's D3D12 runs on needs the "need" rows).
static dev::Result CheckVulkanDriver() {
    NSString* path = [VIaDeviceInfo bundledVulkanDriverPath];
    if (!path) return dev::skip("libMoltenVK.dylib is not in this build (the launcher-only IPA); the IPA with the engine has it.");
    const via::app::GpuCaps caps = via::app::query_vulkan_driver(path.fileSystemRepresentation);
    const auto rows = via::app::evaluate_gpu_caps(caps);
    if (!caps.loaded) return dev::fail("The driver did not load: " + caps.error);
    const int missing = via::app::missing_requirements(rows);
    std::string text = F(@"%@  ·  Vulkan %u.%u.%u  ·  %u device extensions  ·  largest device-local heap %@", ns_of(caps.device_name), caps.api_version >> 22,
                         (caps.api_version >> 12) & 0x3ff, caps.api_version & 0xfff, caps.device_extension_count, ns_of(Bytes(caps.device_local_bytes)));
    for (const auto& r : rows)
        if (r.key.rfind("need_", 0) == 0) AddLine(text, r.title + ": " + r.detail);
    return missing == 0 ? dev::pass(text) : dev::fail(F(@"%d required feature%@ missing.\n%@", missing, missing == 1 ? @"" : @"s", ns_of(text)));
}

// ---- performance -----------------------------------------------------------------------------------------------------------

@interface VIaLinkTarget : NSObject
@property(nonatomic, copy) void (^onFrame)(CADisplayLink*);
- (void)fire:(CADisplayLink*)link;
@end
@implementation VIaLinkTarget
- (void)fire:(CADisplayLink*)link {
    if (self.onFrame) self.onFrame(link);
}
@end

#if defined(VIA_HAVE_PRESENT_TIMING)  // set by ios/CMakeLists.txt for device builds: the Simulator SDK has no presentation timestamps
// Frames of a plain clear, put on the screen in a small preview at a fixed rate with the same calls a game's present uses (a display
// link at that rate, a drawable, presentDrawable:afterMinimumDuration:), and the time each frame reached the display read back. It
// measures what this display and Metal's present can hold; it says nothing about how fast the title draws a frame.
static dev::Result CheckFramePacing(VIaWindowBlock windowBlock, NSInteger fps, double seconds) {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) return NoMetalDevice();
    __block UIWindow* window = nil;
    OnMain(^{ window = windowBlock(); });
    if (!window) return dev::skip("There is no window to show the test frames in.");
    id<MTLCommandQueue> queue = [device newCommandQueue];

    __block UIView* host = nil;
    __block CAMetalLayer* layer = nil;
    OnMain(^{
        host = [UIView new];
        host.frame = CGRectMake(window.bounds.size.width - 128, window.safeAreaInsets.top + 6, 120, 68);
        host.backgroundColor = UIColor.blackColor;
        host.layer.borderColor = [VIaTheme.accentB CGColor];
        host.layer.borderWidth = 1;
        layer = [CAMetalLayer layer];
        layer.device = device;
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.framebufferOnly = YES;
        layer.frame = host.bounds;
        layer.drawableSize = CGSizeMake(240, 136);
        [host.layer addSublayer:layer];
        [window addSubview:host];
    });

    NSLock* lock = [NSLock new];
    NSMutableArray<NSNumber*>* shown = [NSMutableArray new];  // presentedTime of each frame, 0 for a frame that was never shown
    __block NSInteger requested = 0, no_drawable = 0;
    const NSInteger wanted = (NSInteger)llround(seconds * (double)fps);
    dispatch_semaphore_t finished = dispatch_semaphore_create(0);
    VIaLinkTarget* target = [VIaLinkTarget new];
    __block CADisplayLink* link = nil;
    target.onFrame = ^(CADisplayLink* l) {
        if (requested >= wanted) return;
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) {
            ++no_drawable;
            return;
        }
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = drawable.texture;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        const double phase = (double)requested / (double)fps;  // the colour sweeps once a second
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0.5 + 0.5 * std::sin(phase * 6.2831853), 0.35, 0.5 + 0.5 * std::cos(phase * 6.2831853), 1);
        id<MTLCommandBuffer> commands = [queue commandBuffer];
        [[commands renderCommandEncoderWithDescriptor:pass] endEncoding];
        [drawable addPresentedHandler:^(id<MTLDrawable> presented) {
            [lock lock];
            [shown addObject:@(presented.presentedTime)];
            [lock unlock];
        }];
        [commands presentDrawable:drawable afterMinimumDuration:1.0 / (double)fps];
        [commands commit];
        if (++requested >= wanted) {
            [l invalidate];
            dispatch_semaphore_signal(finished);
        }
    };
    OnMain(^{
        link = [CADisplayLink displayLinkWithTarget:target selector:@selector(fire:)];
        link.preferredFrameRateRange = CAFrameRateRangeMake((float)fps, (float)fps, (float)fps);
        [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    });
    const bool produced = Wait(finished, seconds + 6);
    OnMain(^{
        [link invalidate];
        [host removeFromSuperview];
    });
    if (!produced)
        return dev::fail(F(@"Only %ld of %ld frames were produced in %.0f seconds (the app must be in the foreground, with the screen on).", (long)requested, (long)wanted, seconds + 6));
    for (int wait = 0; wait < 20; ++wait) {  // the last presented handlers arrive a moment after the last frame
        [lock lock];
        const NSUInteger have = shown.count;
        [lock unlock];
        if ((NSInteger)have >= requested) break;
        [NSThread sleepForTimeInterval:0.05];
    }

    [lock lock];
    NSArray<NSNumber*>* times = [shown copy];
    [lock unlock];
    std::vector<double> intervals;
    double previous = 0;
    NSInteger dropped = 0;
    for (NSNumber* t in times) {
        if (t.doubleValue <= 0) {
            ++dropped;
            continue;
        }
        if (previous > 0) intervals.push_back((t.doubleValue - previous) * 1000.0);
        previous = t.doubleValue;
    }
    if (intervals.size() < 10) return dev::fail(F(@"%lu frames were shown out of %ld requested (%ld dropped): too few to measure.", (unsigned long)times.count - dropped, (long)requested, (long)dropped));
    std::vector<double> sorted = intervals;
    std::sort(sorted.begin(), sorted.end());
    auto percentile = [&](double q) { return sorted[std::min(sorted.size() - 1, (size_t)std::ceil(q * (double)sorted.size()) - 1)]; };
    double mean = 0;
    for (double v : intervals) mean += v;
    mean /= (double)intervals.size();
    double variance = 0;
    for (double v : intervals) variance += (v - mean) * (v - mean);
    const double deviation = std::sqrt(variance / (double)intervals.size());
    const double target_ms = 1000.0 / (double)fps;
    size_t near = 0, late = 0;
    for (double v : intervals) {
        if (std::fabs(v - target_ms) <= 2.0) ++near;
        if (v > target_ms * 1.5) ++late;
    }
    __block NSString* conditions = nil;
    OnMain(^{
        conditions = [NSString stringWithFormat:@"thermal %@%@, display up to %ld Hz", [VIaDeviceInfo thermalStateName], [VIaDeviceInfo lowPowerMode] ? @", Low Power Mode on" : @"",
                                                (long)UIScreen.mainScreen.maximumFramesPerSecond];
    });
    std::string text = F(@"%ld fps asked: %lu frames shown, %ld dropped, %ld times no drawable was free  ·  interval mean %.2f ms (target %.2f), deviation %.2f ms", (long)fps,
                         (unsigned long)times.count - dropped, (long)dropped, (long)no_drawable, mean, target_ms, deviation);
    AddLine(text, F(@"median %.2f ms, 95%% %.2f ms, 99%% %.2f ms, longest %.2f ms  ·  %.0f%% of frames within 2 ms of the target, %lu later than 1.5 x the target", percentile(0.5),
                    percentile(0.95), percentile(0.99), sorted.back(), 100.0 * (double)near / (double)intervals.size(), (unsigned long)late));
    AddLine(text, std_of(conditions));
    AddLine(text, "A plain clear of a small layer: this is the pacing of the display path, not of the title.");
    if ([VIaDeviceInfo isSimulator]) return dev::info(text + "\nThe Simulator paces by the Mac's display: not a phone's figures.");
    const bool steady = dropped == 0 && no_drawable == 0 && std::fabs(mean - target_ms) <= 1.0 && percentile(0.99) <= target_ms * 1.25 && late == 0;
    return steady ? dev::pass(text) : dev::fail(text);
}
#else
// A build for the iOS Simulator: its SDK has no addPresentedHandler:, presentedTime or presentDrawable:afterMinimumDuration:, so no frame
// time could be read back. The IPA for a phone is built against the phone's SDK and runs this check.
static dev::Result CheckFramePacing(VIaWindowBlock, NSInteger, double) {
    return dev::skip("This build is for the iOS Simulator, whose SDK has no presentation timestamps, so the frame pacing was not measured. The IPA for a phone is built against the phone's SDK and runs this check.");
}
#endif

// ---- storage ---------------------------------------------------------------------------------------------------------------

static dev::Result CheckStorageSpace() {
    const uint64_t free = [VIaDeviceInfo freeDiskBytes];
    if (!free) return dev::skip("iOS did not say how much space is free.");
    const std::string text = F(@"%@ free  ·  a run writes its caches, the saves and the log here; below %@ storage is low", ns_of(Bytes(free)), ns_of(Bytes(via::app::kLowFreeBytes)));
    return free >= via::app::kLowFreeBytes ? dev::pass(text) : dev::fail(text);
}

// 64 MiB written to the app's storage and flushed, then read back without the cache and compared.
static dev::Result CheckStorageSpeed() {
    NSString* path = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"via-devtest-%d.bin", (int)getpid()]];
    const size_t chunk = 1u << 20;
    const int chunks = 64;
    std::vector<uint64_t> buffer(chunk / 8);
    auto fill_and_hash = [&](int index, uint64_t* hash) {
        uint64_t x = 0x9E3779B97F4A7C15ull ^ (uint64_t)index;
        uint64_t h = *hash;
        for (uint64_t& word : buffer) {
            x ^= x << 13;
            x ^= x >> 7;
            x ^= x << 17;
            word = x;
            h = (h ^ x) * 0x100000001B3ull;
        }
        *hash = h;
    };
    auto hash_only = [&](uint64_t hash) {
        for (uint64_t word : buffer) hash = (hash ^ word) * 0x100000001B3ull;
        return hash;
    };
    uint64_t written_hash = 0xCBF29CE484222325ull, read_hash = 0xCBF29CE484222325ull;
    double write_seconds = 0, read_seconds = 0;
    int fd = open(path.fileSystemRepresentation, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (fd < 0) return dev::fail(F(@"Could not create a file in the app's temporary folder (errno %d).", errno));
    for (int i = 0; i < chunks; ++i) {
        fill_and_hash(i, &written_hash);
        const CFTimeInterval t = CACurrentMediaTime();
        size_t done = 0;
        const char* bytes = reinterpret_cast<const char*>(buffer.data());
        while (done < chunk) {
            const ssize_t n = write(fd, bytes + done, chunk - done);
            if (n <= 0) {
                const int e = errno;
                close(fd);
                unlink(path.fileSystemRepresentation);
                return dev::fail(F(@"A write failed after %d MiB (errno %d).", i, e));
            }
            done += (size_t)n;
        }
        write_seconds += CACurrentMediaTime() - t;
    }
    const CFTimeInterval flush_started = CACurrentMediaTime();
    fcntl(fd, F_FULLFSYNC);
    write_seconds += CACurrentMediaTime() - flush_started;
    close(fd);

    fd = open(path.fileSystemRepresentation, O_RDONLY);
    if (fd < 0) return dev::fail(F(@"Could not open the file again (errno %d).", errno));
    fcntl(fd, F_NOCACHE, 1);
    for (int i = 0; i < chunks; ++i) {
        const CFTimeInterval t = CACurrentMediaTime();
        size_t done = 0;
        char* bytes = reinterpret_cast<char*>(buffer.data());
        while (done < chunk) {
            const ssize_t n = read(fd, bytes + done, chunk - done);
            if (n <= 0) break;
            done += (size_t)n;
        }
        read_seconds += CACurrentMediaTime() - t;
        if (done < chunk) {
            close(fd);
            unlink(path.fileSystemRepresentation);
            return dev::fail(F(@"The file came back short: %d MiB of %d.", i, chunks));
        }
        read_hash = hash_only(read_hash);
    }
    close(fd);
    unlink(path.fileSystemRepresentation);
    const double mib = (double)chunks;
    const std::string text = F(@"%d MiB written and flushed at %.0f MB/s, read back at %.0f MB/s (without the cache)", chunks, mib * 1.048576 / write_seconds, mib * 1.048576 / read_seconds);
    if (read_hash != written_hash) return dev::fail(text + "\nWhat came back is not what was written.");
    return dev::pass(text + "\nWhat came back equals what was written.");
}

static NSData* ExpectedNotes() {
    NSMutableString* s = [NSMutableString new];
    for (int i = 0; i < 40; ++i) [s appendFormat:@"developer test line %03d: unpacked by the system's libarchive\n", i];
    return [s dataUsingEncoding:NSASCIIStringEncoding];
}

static NSData* ExpectedData() {
    NSMutableData* d = [NSMutableData dataWithLength:256];
    uint8_t* p = static_cast<uint8_t*>(d.mutableBytes);
    for (int i = 0; i < 256; ++i) p[i] = static_cast<uint8_t>((i * 7 + 3) & 255);
    return d;
}

// Unpacks the two tiny archives in the app through the system's libarchive, the code that unpacks a player's ZIP or RAR.
static dev::Result CheckArchive() {
    std::string library;
    if (!via::app::archive_library_ready(&library)) return dev::fail("The system's libarchive cannot be used: " + library);
    NSFileManager* files = NSFileManager.defaultManager;
    NSString* dir = [NSTemporaryDirectory() stringByAppendingPathComponent:[NSString stringWithFormat:@"via-devtest-archives-%d", (int)getpid()]];
    [files removeItemAtPath:dir error:nil];
    if (![files createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil]) return dev::fail("Could not make a folder in the app's temporary storage.");
    NSString* zip_path = [dir stringByAppendingPathComponent:@"dev.zip"];
    NSString* rar_path = [dir stringByAppendingPathComponent:@"dev.rar"];
    [[NSData dataWithBytes:kDevTestZip length:sizeof kDevTestZip] writeToFile:zip_path atomically:NO];
    [[NSData dataWithBytes:kDevTestRar5 length:sizeof kDevTestRar5] writeToFile:rar_path atomically:NO];

    via::app::ArchiveOptions options;
    options.require_shaders_rpf = false;  // these are not game folders
    std::string text = library;
    std::string failure;
    auto unpack = [&](NSString* archive, NSString* out_name, via::app::ArchiveKind expected, uint64_t* files_written) -> NSString* {
        const via::app::VolumeSet set = via::app::order_archive_volumes({std_of(archive)});
        if (!set.error.empty()) {
            failure = set.error;
            return nil;
        }
        if (set.kind != expected) {
            failure = std::string("recognised as ") + via::app::archive_kind_name(set.kind) + " instead of " + via::app::archive_kind_name(expected);
            return nil;
        }
        const via::app::ArchiveScan scan = via::app::scan_archive(set.paths, options);
        if (!scan.ok) {
            failure = "scan: " + scan.error;
            return nil;
        }
        NSString* out_dir = [dir stringByAppendingPathComponent:out_name];
        const via::app::ExtractResult result = via::app::extract_archive(set.paths, std_of(out_dir), options, &scan);
        if (!result.ok) {
            failure = "unpack: " + result.error;
            return nil;
        }
        *files_written = result.files_written;
        return out_dir;
    };
    auto same = [&](NSString* path, NSData* expected) {
        NSData* actual = [NSData dataWithContentsOfFile:path];
        return actual != nil && [actual isEqualToData:expected];
    };

    uint64_t zip_files = 0, rar_files = 0;
    NSString* zip_out = unpack(zip_path, @"zip", via::app::ArchiveKind::Zip, &zip_files);
    bool ok = zip_out != nil;
    if (ok) {
        const bool right = zip_files == 3 && same([zip_out stringByAppendingPathComponent:@"pkg/notes.txt"], ExpectedNotes()) &&
                           same([zip_out stringByAppendingPathComponent:@"pkg/data.bin"], ExpectedData()) &&
                           same([zip_out stringByAppendingPathComponent:@"pkg/sub/zero.bin"], [NSData data]);
        if (!right) {
            ok = false;
            failure = F(@"ZIP: %llu files came out, and they are not what the archive holds.", (unsigned long long)zip_files);
        } else {
            AddLine(text, "ZIP (deflated, stored, empty file): 3 files unpacked, every byte equal");
        }
    } else {
        failure = "ZIP: " + failure;
    }
    if (ok) {
        NSString* rar_out = unpack(rar_path, @"rar", via::app::ArchiveKind::Rar5, &rar_files);
        if (!rar_out) {
            ok = false;
            failure = "RAR 5: " + failure;
        } else if (rar_files != 1 || !same([rar_out stringByAppendingPathComponent:@"helloworld.txt"], [@"hello libarchive test suite!\n" dataUsingEncoding:NSASCIIStringEncoding])) {
            ok = false;
            failure = F(@"RAR 5: %llu files came out, and helloworld.txt is not what the archive holds.", (unsigned long long)rar_files);
        } else {
            AddLine(text, "RAR 5 (stored): 1 file unpacked, every byte equal");
        }
    }
    [files removeItemAtPath:dir error:nil];
    return ok ? dev::pass(text) : dev::fail(failure + "\n" + text);
}

// ---- input -----------------------------------------------------------------------------------------------------------------

static dev::Result CheckControllers() {
    __block std::string text;
    OnMain(^{
        for (GCController* c in GCController.controllers) {
            NSString* battery = @"";
            if (c.battery) battery = [NSString stringWithFormat:@", battery %.0f%%", c.battery.batteryLevel * 100];
            AddLine(text, F(@"%@  (%@, %@%@)", c.vendorName ?: @"controller", c.productCategory ?: @"unknown category", c.extendedGamepad ? @"extended gamepad" : @"no extended gamepad", battery));
        }
    });
    if (text.empty()) return dev::info("No controller is connected. Connect a DualSense in Settings, Bluetooth, and run the tests again.");
    return dev::info(text);
}

// ---- the code pages: a mistake is found at its line, before anything is saved ------------------------------------------------

static dev::Result CheckMetalMistakes() {
    if (!MTLCreateSystemDefaultDevice()) return NoMetalDevice();
    const std::string good = "kernel void own(device float* x [[buffer(0)]]) {\n    x[0] = 1;\n}\n", bad = "kernel void own(device float* x [[buffer(0)]]) {\n    x[0] = one;\n}\n";
    const via::app::CodeCheck right = via::app::compile_code(good, 31, true, good), wrong = via::app::compile_code(bad, 31, true, good);
    if (!right.ok) return dev::fail("A text without a mistake was refused: " + right.problem);
    if (wrong.ok || wrong.notes.empty() || wrong.notes[0].line != 2) return dev::fail("The mistake in line 2 was not found there.");
    return dev::pass("line 2: " + wrong.notes[0].text + "\n" + F(@"compiled in %.0f ms", right.millis));
}

static const char* const kLongestScript = "rdna2spirv.py";

static std::string LongestScript() {
    __block std::string text, error;
    OnMain(^{ [VIaCodeDesk.shared readOriginal:{via::app::CodeRef::Kind::Script, kLongestScript, 0} text:&text error:&error]; });
    return text;
}

static dev::Result CheckScriptMistakes() {
    std::string error = VIaStartPython();
    if (!error.empty()) return dev::fail(error);
    const std::string text = LongestScript();
    const size_t lines = static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
    std::vector<via::ScriptNote> notes;
    if (!lines || !via::python_check(text, kLongestScript, notes, error) || !notes.empty()) return dev::fail("The script of this app has a mistake: " + (notes.empty() ? error : notes[0].text));
    const double began = CACurrentMediaTime();
    if (!via::python_check(text + "def broken(:\n", kLongestScript, notes, error) || notes.size() != 1 || !notes[0].error || notes[0].line != lines + 1)
        return dev::fail(F(@"The mistake in line %zu was not found there. ", lines + 1) + error);
    return dev::pass(F(@"line %zu: ", notes[0].line) + notes[0].text + "\n" + F(@"%zu lines read in %.0f ms", lines + 1, (CACurrentMediaTime() - began) * 1000));
}

static dev::Result CheckEditor(VIaWindowBlock windowBlock) {
    const std::string text = LongestScript();
    __block std::string result;
    __block bool ok = false;
    __block VIaCodeTextView* v;
    std::string (^place)(void) = ^{
        return F(@"  ·  the screen at %.0f of %.0f, line %zu %@", v.field.contentOffset.y, v.field.contentSize.height, v.line, [v showsLine:v.line] ? @"on it" : @"not on it");
    };
    OnMain(^{
        v = [[VIaCodeTextView alloc] initWithLanguage:via::app::CodeLanguage::Python];
        v.text = ns_of(text);
        const size_t last = v.lineCount - 1;
        [v putCursorAtLine:last column:0];  // a page opened at a line, and typed into before it is on the screen
        [v.field insertText:@"x"];
        ok = v.line == last && v.column == 2;
        v.frame = CGRectMake(0, 0, 400, 600);
        v.alpha = 0.02;  // in a window, so that everything a person would see is really made
        [windowBlock() addSubview:v];
        const auto timed = [](void (^work)(void)) {
            const double began = CACurrentMediaTime();
            work();
            return (CACurrentMediaTime() - began) * 1000;
        };
        const double opened = timed(^{ v.text = ns_of(text); [v layoutIfNeeded]; });
        const size_t wanted = v.lineCount - 1;
        const double shown = timed(^{ [v goToLine:wanted column:0]; });
        result = F(@"typed before it is on the screen: %@", ok ? @"at its line" : @"NOT at its line");
        ok = ok && v.lineCount > 1 && v.line == wanted && [v showsLine:wanted];
        AddLine(result, F(@"%zu lines: opened in %.0f ms, the end of the text shown in %.0f ms", v.lineCount, opened, shown) + place());
        const double typed = timed(^{ [v.field insertText:@"x"]; });
        ok = ok && v.text.length == ns_of(text).length + 1;
        AddLine(result, F(@"one key in %.1f ms", typed) + place());
    });
    usleep(400'000);  // what the field does to itself in the next turns must leave the line where it is
    OnMain(^{
        ok = ok && [v showsLine:v.line];
        AddLine(result, "a moment later" + place());
        [v removeFromSuperview];
        v = nil;
    });
    return ok ? dev::pass(result) : dev::fail(result);
}

// ---- the game --------------------------------------------------------------------------------------------------------------

struct GameFacts {
    bool present = false, unfinished = false;
    via::app::Scan scan;
};
static GameFacts Game() {
    __block GameFacts f;
    OnMain(^{ f = {VIaGame.shared.name != nil, static_cast<bool>(VIaGame.shared.unpackUnfinished), [VIaGame.shared scan]}; });
    return f;
}

static dev::Result CheckGameFolder() {
    const GameFacts f = Game();
    if (!f.present) return dev::skip("There is no game in the app. Add one on the Play page first.");
    if (f.unfinished) return dev::fail("The unpacking of this game did not finish; add its archive again.");
    if (f.scan.ready()) return dev::pass("package folder: " + f.scan.package_dir + "\nexecutable: " + f.scan.executables.front());
    std::string text;
    for (const std::string& p : f.scan.problems) AddLine(text, p);
    return dev::fail(text.empty() ? "The folder is not ready." : text);
}

static dev::Result CheckGameShaders() {
    using via::app::Check;
    if (!Game().scan.ready()) return dev::skip("There is no complete game in the app.");
    __block std::vector<Check> checks;
    __block NSString* folder = nil;
    OnMain(^{
        checks = [VIaSetup.shared checks];
        folder = [VIaShaders.shared folderFor:[VIaGame.shared scan]];
    });
    std::string text = folder ? "folder: " + std_of(folder) : "";
    bool fine = true, working = false;
    for (const char* key : {"shaders", "textures"}) {
        const Check* c = via::app::find_check(checks, key);
        if (!c) continue;  // no textures to unpack, or a profile in the game's folder
        AddLine(text, c->title + ": " + c->detail);
        fine = fine && c->state == Check::State::Fine;
        working = working || c->state == Check::State::Working;
    }
    return fine ? dev::pass(text) : working ? dev::info(text) : dev::fail(text);
}

// ---- the list --------------------------------------------------------------------------------------------------------------

std::vector<dev::Case> VIaDeviceCases(VIaWindowBlock window) {
    VIaWindowBlock window_of = [window copy];
    auto make = [](const char* id, const char* group, const char* title, std::function<dev::Result()> run) {
        dev::Case c;
        c.id = id;
        c.group = group;
        c.title = title;
        c.run = std::move(run);
        return c;
    };
    return {
        make("platform.phone", "Platform", "This phone", [] { return CheckPhone(); }),
        make("platform.signing", "Platform", "Entitlements of this install", [] { return CheckSigning(); }),
        make("platform.console", "Platform", "Console: errors printed and logged reach it", [] { return CheckConsole(); }),
        make("memory.fit", "Memory", "What this app may hold, against the title's phases", [] { return CheckMemoryFit(); }),
        make("memory.address_space", "Memory", "Address space the engine's layout needs", [] { return CheckAddressSpace(); }),
        make("memory.file", "Memory", "The game's memory in a file: what iOS counts, and the GPU in it", [] { return CheckFileMemory(); }),
        make("engine.jit", "Engine", "Code memory (JIT)", [] { return CheckJit(); }),
        make("engine.selftest", "Engine", "x86-64 code through FEXCore", [] { return CheckEngineSelfTest(); }),
        make("code.metal", "Code pages", "A mistake in a Metal text is found", [] { return CheckMetalMistakes(); }),
        make("code.scripts", "Code pages", "A mistake in the shader translator is found", [] { return CheckScriptMistakes(); }),
        make("code.editor", "Code pages", "The editor with the longest script", [window_of] { return CheckEditor(window_of); }),
        make("gpu.metal_device", "Graphics", "Metal device", [] { return CheckMetalDevice(); }),
        make("gpu.metal_compute", "Graphics", "Metal compute round trip", [] { return CheckMetalCompute(); }),
        make("gpu.metalfx", "Graphics", "MetalFX upscaling", [] { return CheckMetalFX(); }),
        make("gpu.vulkan_driver", "Graphics", "Vulkan on Metal: driver and the layer's requirements", [] { return CheckVulkanDriver(); }),
        make("perf.pacing30", "Performance", "Steady 30 fps on the display path", [window_of] { return CheckFramePacing(window_of, 30, 4.0); }),
        make("perf.pacing_max", "Performance", "The display's highest frame rate", [window_of] {
            __block NSInteger hz = 0;
            __block bool low_power = false;
            OnMain(^{
                hz = UIScreen.mainScreen.maximumFramesPerSecond;
                low_power = [VIaDeviceInfo lowPowerMode];
            });
            if (low_power) return dev::skip("Low Power Mode holds the display at 60 Hz: switch it off to measure.");
            return CheckFramePacing(window_of, hz, 3.0);
        }),
        make("storage.space", "Storage", "Free space", [] { return CheckStorageSpace(); }),
        make("storage.speed", "Storage", "Write and read back 64 MiB", [] { return CheckStorageSpeed(); }),
        make("storage.archive", "Storage", "ZIP and RAR unpacked by the system's libarchive", [] { return CheckArchive(); }),
        make("input.controllers", "Input", "Game controllers", [] { return CheckControllers(); }),
        make("game.folder", "Game", "Game folder", [] { return CheckGameFolder(); }),
        make("game.shaders", "Game", "Translated shaders", [] { return CheckGameShaders(); }),
    };
}
