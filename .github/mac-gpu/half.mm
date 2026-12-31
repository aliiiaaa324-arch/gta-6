// half.mm FILE.metal: every float, every pair of halves, many triples, against the translator's integer forms, in fast and safe mode.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstring>
int main(int, char** argv) {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice(); id<MTLCommandQueue> queue = [dev newCommandQueue]; printf("%s\n", dev.name.UTF8String);
        NSString* text = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:nil];
        for (int fast = 1; fast >= 0; --fast) {
            MTLCompileOptions* c = [MTLCompileOptions new]; c.languageVersion = MTLLanguageVersion3_1; c.mathMode = fast ? MTLMathModeFast : MTLMathModeSafe;
            NSError* e = nil; id<MTLLibrary> lib = [dev newLibraryWithSource:text options:c error:&e]; if (!lib) { printf("%s\n", e.localizedDescription.UTF8String); return 1; }
            for (NSString* name in @[@"floats", @"pairs", @"triples", @"denormals", @"rounds"]) {
                id<MTLComputePipelineState> p = [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:name] error:&e]; if (!p) { printf("%s\n", e.localizedDescription.UTF8String); return 1; }
                id<MTLBuffer> out = [dev newBufferWithLength:1024 options:MTLResourceStorageModeShared]; memset(out.contents, 0, 1024); double time = 0;
                const uint64_t part = 1u << 26;
                for (uint64_t at = 0; at < 1ull << 32; at += part) @autoreleasepool {
                    id<MTLCommandBuffer> cb = [queue commandBuffer]; id<MTLComputeCommandEncoder> k = [cb computeCommandEncoder]; [k setComputePipelineState:p]; [k setBuffer:out offset:0 atIndex:0]; uint32_t base = uint32_t(at); [k setBytes:&base length:4 atIndex:1];
                    [k dispatchThreads:MTLSizeMake(part, 1, 1) threadsPerThreadgroup:MTLSizeMake(p.threadExecutionWidth * 8, 1, 1)]; [k endEncoding]; [cb commit]; [cb waitUntilCompleted];
                    if (cb.status != MTLCommandBufferStatusCompleted) { printf("GPU ERROR %s\n", cb.error.localizedDescription.UTF8String); return 1; } time += cb.GPUEndTime - cb.GPUStartTime;
                }
                const uint32_t* w = (const uint32_t*)out.contents; printf("%s %s: %.1f s, wrong by kind:", fast ? "fast" : "safe", name.UTF8String, time); for (int i = 0; i < 14; ++i) printf(" %u", w[i]); printf("\n");
                for (uint32_t i = 0; i < 10 && i < w[16]; ++i) { const uint32_t* f = w + 17 + i * 6; printf("   kind %u: %08x %08x %08x gives %08x, should be %08x\n", f[0], f[1], f[2], f[3], f[4], f[5]); }
                fflush(stdout);
            }
        }
    }
}
