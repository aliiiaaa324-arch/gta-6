// half_test HALF.metal: every float, every pair of halves and 2^32 triples of them on this GPU against the translator's integer forms, with
// the math mode the engine compiles the title's shaders in (d3d12_metal/src/metal_shaders.cpp).
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>

struct Check { const char* kernel; const char* kinds[14]; uint32_t allowed; };      // allowed: a bit for each kind that may differ
static const uint32_t kFewTriples = 1u << 18;                                        // of 2^32: rounded to a float first, then to a half
static const Check kChecks[] = {
    {"floats", {"nearest, of a NaN", "nearest, NaN lost", "nearest, denormal", "nearest, tiny", "nearest", "toward zero, of a NaN", "toward zero, NaN lost",
                "toward zero, denormal", "toward zero, tiny", "toward zero", "there and back", "widened, of a NaN", "widened", "two at once"}, 1u << 0 | 1u << 5 | 1u << 11},
    {"pairs", {"added as floats", "multiplied as floats", "added", "multiplied"}, 0},
    {"triples", {"multiply-add", "multiply-add as floats", "two multiply-adds"}, 1u << 1},
    {"denormals", {"product", "sum", "multiply-add", "smaller one", "bits kept", "product and sum"}, 1u << 3},
    {"rounds", {"floor of a NaN", "floor, denormal", "floor", "ceil, denormal", "ceil", "fract, not finite", "fract, denormal", "fract", "int of a NaN", "int",
                "uint of a NaN", "uint"}, 0},
};

int main(int argc, char** argv) {
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        NSError* error = nil;
        NSString* text = argc > 1 ? [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&error] : nil;
        MTLCompileOptions* options = [MTLCompileOptions new];
        options.languageVersion = MTLLanguageVersion3_1;
        options.mathMode = MTLMathModeFast;
        id<MTLLibrary> library = text ? [device newLibraryWithSource:text options:options error:&error] : nil;
        if (!library) { std::printf("FAIL  %s\n", error ? error.localizedDescription.UTF8String : "half_test HALF.metal"); return 1; }
        std::printf("%s\n", device.name.UTF8String);
        int failed = 0;
        for (const Check& check : kChecks) {
            id<MTLComputePipelineState> pipeline = [device newComputePipelineStateWithFunction:[library newFunctionWithName:@(check.kernel)] error:&error];
            if (!pipeline) { std::printf("FAIL  %s: %s\n", check.kernel, error.localizedDescription.UTF8String); return 1; }
            id<MTLBuffer> out = [device newBufferWithLength:1024 options:MTLResourceStorageModeShared];
            std::memset(out.contents, 0, out.length);
            const uint64_t part = 1u << 26;
            for (uint64_t at = 0; at < 1ull << 32; at += part) @autoreleasepool {
                const uint32_t base = uint32_t(at);
                id<MTLCommandBuffer> cb = [queue commandBuffer];
                id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
                [e setComputePipelineState:pipeline];
                [e setBuffer:out offset:0 atIndex:0];
                [e setBytes:&base length:sizeof base atIndex:1];
                [e dispatchThreads:MTLSizeMake(part, 1, 1) threadsPerThreadgroup:MTLSizeMake(pipeline.threadExecutionWidth * 8, 1, 1)];
                [e endEncoding];
                [cb commit];
                [cb waitUntilCompleted];
                if (cb.status != MTLCommandBufferStatusCompleted) { std::printf("FAIL  %s: %s\n", check.kernel, cb.error.localizedDescription.UTF8String); return 1; }
            }
            const uint32_t* w = static_cast<const uint32_t*>(out.contents);
            for (int i = 0; i < 14 && check.kinds[i]; ++i) {
                const bool may = check.allowed >> i & 1, ok = !w[i] || (may && (std::strcmp(check.kernel, "triples") || w[i] < kFewTriples));
                failed += !ok;
                std::printf("%s  %s, %s: %u differ%s\n", ok ? "ok  " : "FAIL", check.kernel, check.kinds[i], w[i], w[i] && ok ? ", as known" : "");
            }
            for (uint32_t i = 0; failed && i < 10 && i < w[16]; ++i) {
                const uint32_t* f = w + 17 + i * 6;
                std::printf("      %s: %08x %08x %08x gives %08x, should be %08x\n", check.kinds[f[0]], f[1], f[2], f[3], f[4], f[5]);
            }
            std::fflush(stdout);
        }
        std::printf("%d checks failed\n", failed);
        return failed != 0;
    }
}
