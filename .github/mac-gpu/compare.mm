// compare.mm: plays each program of a set (make_set.py) in both forms on this GPU: against the right answer, then with many groups against
// each other and by the clock.   compare FOLDER [groups for the clock] [name part]
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <algorithm>
#include <vector>

struct Program { std::string name, stage = "cs"; unsigned size[3]{}, groups = 0, words = 0, push[2]{}; uint32_t user[16]{}; bool mesh() const { return stage == "ms"; } };
static const unsigned kMeshWords = 2049;
static std::vector<char> file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;

static id<MTLComputePipelineState> pipeline(const std::string& path, unsigned threads, std::string& error) {
    auto text = file(path);
    if (text.empty()) { error = "no text"; return nil; }
    MTLCompileOptions* o = [MTLCompileOptions new];
    o.languageVersion = MTLLanguageVersion3_1;
    o.mathMode = path.find("slowmath") != std::string::npos ? MTLMathModeSafe : MTLMathModeFast;
    if (path.find("noopt") != std::string::npos) o.optimizationLevel = MTLLibraryOptimizationLevelSize;
    NSError* e = nil;
    id<MTLLibrary> lib = [dev newLibraryWithSource:[[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding] options:o error:&e];
    if (!lib) { error = e.localizedDescription.UTF8String; return nil; }
    MTLComputePipelineDescriptor* d = [MTLComputePipelineDescriptor new];
    d.computeFunction = [lib newFunctionWithName:@"main0"];
    d.maxTotalThreadsPerThreadgroup = threads;
    id<MTLComputePipelineState> p = [dev newComputePipelineStateWithDescriptor:d options:MTLPipelineOptionNone reflection:nil error:&e];
    if (!p) error = e.localizedDescription.UTF8String;
    return p;
}

// The descriptors of a "tex" program: eight textures and four samplers under words of their own, the table that turns the words into places, and
// the arrays those are places in.
struct Images {
    NSMutableArray<id<MTLTexture>>* textures = [NSMutableArray array];
    NSMutableArray<id<MTLSamplerState>>* samplers = [NSMutableArray array];
    id<MTLBuffer> words, table, texture_set, sampler_set, table_set;
    static uint32_t fmix(uint32_t h) { h ^= h >> 16; h *= 0x85ebca6bu; h ^= h >> 13; h *= 0xc2b2ae35u; return h ^ h >> 16; }
    void put(const uint32_t key[8], uint32_t place) {
        uint32_t* t = (uint32_t*)table.contents, h = 2166136261u;
        for (int i = 0; i < 8; ++i) h = (h ^ key[i]) * 16777619u;
        h = fmix(h);
        for (uint32_t probe = 0; probe < 8; ++probe) {
            uint32_t* e = t + 1 + ((h + probe) & t[0]) * 10;
            if (e[8]) continue;
            memcpy(e, key, 32); e[8] = place; return;
        }
        abort();
    }
    Images() {
        words = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
        table = [dev newBufferWithLength:4 + 4096 * 40 options:MTLResourceStorageModeShared];
        texture_set = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
        sampler_set = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
        table_set = [dev newBufferWithLength:512 options:MTLResourceStorageModeShared];
        *(uint32_t*)table.contents = 4095;
        *(uint64_t*)table_set.contents = table.gpuAddress;
        uint32_t seed = 77, *w = (uint32_t*)words.contents;
        auto next = [&] { seed = seed * 1664525u + 1013904223u; return seed ^ seed >> 15; };
        std::vector<uint32_t> texels(256 * 256);
        for (uint32_t i = 0; i < 8; ++i) {
            MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:256 height:256 mipmapped:NO];
            d.usage = MTLTextureUsageShaderRead; d.storageMode = MTLStorageModeShared;
            id<MTLTexture> t = [dev newTextureWithDescriptor:d];
            for (uint32_t& x : texels) x = next();
            [t replaceRegion:MTLRegionMake2D(0, 0, 256, 256) mipmapLevel:0 withBytes:texels.data() bytesPerRow:1024];
            [textures addObject:t];
            for (int k = 0; k < 8; ++k) w[i * 8 + k] = next();
            w[i * 8 + 1] = (w[i * 8 + 1] & ~(511u << 20)) | 56u << 20;   // the console's number of the format
            w[i * 8 + 7] = i + 1;                                        // for a form that needs no table
            put(w + i * 8, i + 1);
            ((MTLResourceID*)texture_set.contents)[i + 1] = t.gpuResourceID;
        }
        for (uint32_t i = 0; i < 4; ++i) {
            MTLSamplerDescriptor* d = [MTLSamplerDescriptor new];
            d.supportArgumentBuffers = YES; d.minFilter = d.magFilter = i & 1 ? MTLSamplerMinMagFilterNearest : MTLSamplerMinMagFilterLinear;
            d.sAddressMode = d.tAddressMode = i & 2 ? MTLSamplerAddressModeRepeat : MTLSamplerAddressModeClampToEdge;
            id<MTLSamplerState> m = [dev newSamplerStateWithDescriptor:d];
            [samplers addObject:m];
            uint32_t key[8]; for (int k = 0; k < 4; ++k) w[64 + i * 4 + k] = key[k] = k == 3 ? i + 1 : next(); for (int k = 4; k < 8; ++k) key[k] = 0xFFFFFFFFu;
            put(key, i + 1);
            ((MTLResourceID*)sampler_set.contents)[i + 1] = m.gpuResourceID;
        }
    }
};

static double play(id<MTLComputePipelineState> p, const Program& a, unsigned groups, id<MTLBuffer> in, id<MTLBuffer> out, unsigned words, int repeats, int form) {
    const unsigned threads = a.size[0] * a.size[1] * a.size[2];
    uint32_t push[36]{};
    memcpy(push, a.user, sizeof a.user);
    const uint64_t to = out.gpuAddress, from = in.gpuAddress;
    const uint32_t v[8] = {uint32_t(to), uint32_t(to >> 32) | 4u << 16, words, 0x4FAC, uint32_t(from), uint32_t(from >> 32) | 4u << 16, 1024, 0x4FAC};
    memcpy(push, v, sizeof v);
    push[8] = groups * threads * 4; push[9] = groups * threads * 5;
    static Images* images = nullptr;
    if (a.stage == "tex") {
        if (!images) images = new Images;
        const uint64_t w = images->words.gpuAddress;
        memcpy(push, &w, 8); memcpy(push + 4, v, 16); push[8] = push[9] = 0;
    }
    if (a.mesh()) { memcpy(push + 8, v + 4, 16); memcpy(push + 12, a.user + 10, 24); }
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLComputeCommandEncoder> e = [cb computeCommandEncoder];
    [e setComputePipelineState:p];
    [e setBytes:push length:sizeof push atIndex:a.push[form]];
    if (a.mesh()) [e setBuffer:out offset:0 atIndex:30];
    if (a.stage == "tex") {
        [e setBuffer:images->texture_set offset:0 atIndex:1]; [e setBuffer:images->sampler_set offset:0 atIndex:2]; [e setBuffer:images->table_set offset:0 atIndex:3];
        [e useResource:images->words usage:MTLResourceUsageRead]; [e useResource:images->table usage:MTLResourceUsageRead];
        for (id<MTLTexture> t in images->textures) [e useResource:t usage:MTLResourceUsageRead];
    }
    [e useResource:in usage:MTLResourceUsageRead];
    [e useResource:out usage:MTLResourceUsageRead | MTLResourceUsageWrite];
    for (int i = 0; i < repeats; ++i) {
        if (i) [e memoryBarrierWithScope:MTLBarrierScopeBuffers];
        [e dispatchThreadgroups:MTLSizeMake(groups, 1, 1) threadsPerThreadgroup:MTLSizeMake(a.size[0], a.size[1], a.size[2])];
    }
    [e endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    if (cb.status != MTLCommandBufferStatusCompleted) { printf("  GPU ERROR %s\n", cb.error.localizedDescription.UTF8String); return -1; }
    return cb.GPUEndTime - cb.GPUStartTime;
}

int main(int argc, char** argv) {
    @autoreleasepool {
        dev = MTLCreateSystemDefaultDevice();
        queue = [dev newCommandQueue];
        const std::string folder = argv[1], only = argc > 3 ? argv[3] : "";
        const unsigned many = argc > 2 ? atoi(argv[2]) : 512;
        printf("%s\n", dev.name.UTF8String);
        auto words = file(folder + "/input.bin");
        id<MTLBuffer> in = [dev newBufferWithBytes:words.data() length:words.size() options:MTLResourceStorageModeShared];
        std::ifstream list(folder + "/programs.txt");
        std::string line;
        int played = 0, wrong[2]{}, missing = 0, differ = 0;
        double total[2]{}, made[2]{};
        while (std::getline(list, line)) @autoreleasepool {
            Program a;
            std::istringstream s(line);
            s >> a.name >> a.size[0] >> a.size[1] >> a.size[2] >> a.groups >> a.words;
            for (uint32_t& u : a.user) s >> u;
            s >> a.stage >> a.push[0] >> a.push[1];
            if (!only.empty() && a.name.find(only) == std::string::npos) continue;
            ++played;
            const unsigned threads = a.size[0] * a.size[1] * a.size[2], big = a.mesh() ? many * kMeshWords : many * threads * 5 + 16;
            auto want = file(folder + "/" + a.name + ".want");
            id<MTLBuffer> out = [dev newBufferWithLength:std::max(a.words, 1u) * 4 options:MTLResourceStorageModeShared];
            id<MTLBuffer> large[2];
            double best[2] = {1e9, 1e9};
            std::string said;
            id<MTLComputePipelineState> pso[2];
            for (int f = 0; f < 2; ++f) {
                std::string error;
                const double began = CFAbsoluteTimeGetCurrent();
                pso[f] = pipeline(folder + "/" + a.name + (f ? ".lanes" : ".emulated") + ".metal", threads, error);
                made[f] += CFAbsoluteTimeGetCurrent() - began;
                if (!pso[f]) { said += (f ? " lanes: " : " emulated: ") + error.substr(0, 300); missing += f; continue; }
                memset(out.contents, 0, out.length);
                if (a.words) play(pso[f], a, a.groups, in, out, a.words, 1, f);
                const uint32_t *got = (const uint32_t*)out.contents, *right = (const uint32_t*)want.data();
                unsigned bad = 0, first = 0;
                for (unsigned i = 0; i < a.words; ++i) if (got[i] != right[i] && !bad++) first = i;
                char text[200];
                if (bad) { ++wrong[f]; snprintf(text, sizeof text, " %s WRONG in %u of %u words, first %u: %u for %u", f ? "lanes" : "emulated", bad, a.words, first, got[first], right[first]); said += text; }
                if (pso[f].threadExecutionWidth != 32) { snprintf(text, sizeof text, " width %lu", (unsigned long)pso[f].threadExecutionWidth); said += text; }
            }
            if (many && pso[0] && pso[1]) {
                for (int f = 0; f < 2; ++f) large[f] = [dev newBufferWithLength:big * 4 options:MTLResourceStorageModeShared];
                for (int round = 0; round < 3; ++round)
                    for (int f = 0; f < 2; ++f) {
                        memset(large[f].contents, 0, big * 4);
                        const double t = play(pso[f], a, many, in, large[f], big, 1, f);
                        if (t > 0 && t < best[f]) best[f] = t;
                    }
                const uint32_t *x = (const uint32_t*)large[0].contents, *y = (const uint32_t*)large[1].contents;
                unsigned apart = 0, empty = 0;
                if (a.stage == "tex") { for (unsigned i = 0; i < many * threads * 4; ++i) empty += !x[i]; if (empty > many * threads) said += " MOSTLY EMPTY"; }
                for (unsigned i = 0; i < big; ++i) apart += x[i] != y[i];
                char text[200];
                if (apart) { ++differ; snprintf(text, sizeof text, " the forms DIFFER in %u of %u words", apart, big); said += text; }
                for (int f = 0; f < 2; ++f) total[f] += best[f];
                snprintf(text, sizeof text, " us a group %.3f -> %.3f (x%.2f)", best[0] * 1e6 / many, best[1] * 1e6 / many, best[0] / best[1]);
                said += text;
            }
            printf("%s %ux%ux%u%s\n", a.name.c_str(), a.size[0], a.size[1], a.size[2], said.c_str());
            fflush(stdout);
        }
        printf("COMPILED in %.0f -> %.0f ms\n", made[0] * 1e3, made[1] * 1e3);
        printf("RESULT %d programs: emulated wrong %d, lanes wrong %d, lanes not made or not compiled %d, forms differ %d; ms %.2f -> %.2f\n", played, wrong[0], wrong[1], missing, differ,
               total[0] * 1e3, total[1] * 1e3);
    }
}
