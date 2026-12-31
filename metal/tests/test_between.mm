// Pictures between two of the title's (src/between.h) on a real GPU: a square over a striped ground, both moving, and an emblem that stands
// still. The made picture must have the square half way, closer to the truth than either neighbour, and the emblem where it was.
#include "../src/between.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#if __has_include(<MetalFX/MTLFXFrameInterpolator.h>)
#import <MetalFX/MetalFX.h>
// src/between.mm calls MetalFX by name, because the app is built with an SDK that lacks it: these are the names in one that has it.
API_AVAILABLE(macos(26.0), ios(26.0))
[[maybe_unused]] static void names(MTLFXFrameInterpolatorDescriptor* d, id<MTLFXFrameInterpolator> i, id<MTLDevice> dev, id<MTLCommandBuffer> cb, id<MTLTexture> t) {
    d.colorTextureFormat = d.outputTextureFormat = d.depthTextureFormat = d.motionTextureFormat = MTLPixelFormatR32Float;
    d.inputWidth = d.inputHeight = d.outputWidth = d.outputHeight = NSUInteger(1);
    i = [MTLFXFrameInterpolatorDescriptor supportsDevice:dev] ? [d newFrameInterpolatorWithDevice:dev] : nil;
    [[maybe_unused]] const MTLTextureUsage u = i.colorTextureUsage | i.outputTextureUsage | i.depthTextureUsage | i.motionTextureUsage;
    i.colorTexture = i.prevColorTexture = i.depthTexture = i.motionTexture = i.outputTexture = t;
    i.motionVectorScaleX = i.motionVectorScaleY = i.deltaTime = i.nearPlane = i.farPlane = i.fieldOfView = i.aspectRatio = i.jitterOffsetX = i.jitterOffsetY = float(1);
    [i setDepthReversed:YES];
    [i setShouldResetHistory:YES];
    [i encodeToCommandBuffer:cb];
}
#endif

using namespace gta6rt::metal;

namespace {

constexpr int kW = 640, kH = 360, kScale = 2;  // the world is drawn at half the size
int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) ++failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

// `t`: 0 the frame before, 1 the frame now. In a frame the square goes 40 to the right and 12 down, the ground 16 to the left.
std::vector<std::uint8_t> picture(double t) {
    std::vector<std::uint8_t> p(kW * kH * 4, 255);
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            const double gx = x + 16 * t, wave = 0.5 + 0.5 * std::sin(gx * 0.21) * std::cos(y * 0.17);
            double c[3] = {60 + 60 * wave, 70 + 80 * wave, 40 + 50 * wave};
            const double sx = x - (200 + 40 * t), sy = y - (120 + 12 * t);
            if (sx >= 0 && sx < 90 && sy >= 0 && sy < 90) c[0] = 220, c[1] = 120 + sx, c[2] = 40 + sy;
            if (x >= 20 && x < 80 && y >= 20 && y < 50) c[0] = c[1] = c[2] = (x / 6 + y / 6) % 2 ? 250 : 10;
            for (int i = 0; i < 3; ++i) p[(y * kW + x) * 4 + i] = std::uint8_t(c[i]);
        }
    return p;
}

double apart(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int x0, int y0, int x1, int y1) {
    double sum = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            for (int i = 0; i < 3; ++i) sum += std::abs(int(a[(y * kW + x) * 4 + i]) - int(b[(y * kW + x) * 4 + i]));
    return sum / ((x1 - x0) * (y1 - y0) * 3);
}

id<MTLTexture> filled(id<MTLDevice> dev, id<MTLCommandBuffer> cb, MTLPixelFormat format, int w, int h, const void* bytes, int texel) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    id<MTLBuffer> b = [dev newBufferWithBytes:bytes length:std::size_t(w) * h * texel options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> enc = [cb blitCommandEncoder];
    [enc copyFromBuffer:b sourceOffset:0 sourceBytesPerRow:w * texel sourceBytesPerImage:w * h * texel sourceSize:MTLSizeMake(w, h, 1) toTexture:t destinationSlice:0
        destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [enc endEncoding];
    return t;
}

}  // namespace

int main() {
    @autoreleasepool {
        id<MTLDevice> dev = MTLCreateSystemDefaultDevice();
        if (!dev) return std::printf("no GPU\n"), 77;
        id<MTLCommandQueue> queue = [dev newCommandQueue];
        const auto before = picture(0), now = picture(1), truth = picture(0.5);
        const int w = kW / kScale, h = kH / kScale;
        std::vector<float> depth(w * h), motion(w * h * 2);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const bool square = x * kScale >= 240 && x * kScale < 330 && y * kScale >= 132 && y * kScale < 222;
                depth[y * w + x] = square ? 0.5f : 0.01f;  // reversed: the square is nearer
                motion[(y * w + x) * 2] = square ? -40.f / kW : 16.f / kW, motion[(y * w + x) * 2 + 1] = square ? -12.f / kH : 0;  // of the whole picture
            }
        for (const Between mode : {Between::light, Between::metalfx}) {
            set_between_mode(mode);
            BetweenMaker maker(dev);
            id<MTLBuffer> back = [dev newBufferWithLength:kW * kH * 4 options:MTLResourceStorageModeShared];
            id<MTLTexture> made = nil;
            double ms = 0;
            for (int i = 0; i < 3; ++i) {
                id<MTLCommandBuffer> cb = [queue commandBuffer];
                WorldInputs in;
                in.depth = filled(dev, cb, MTLPixelFormatR32Float, w, h, depth.data(), 4);
                in.motion = filled(dev, cb, MTLPixelFormatRG32Float, w, h, motion.data(), 8);
                in.width = w, in.height = h, in.scale_x = w, in.scale_y = h, in.near_plane = 0.1f, in.far_plane = 1000, in.fov_y = 1;
                id<MTLTexture> a = filled(dev, cb, MTLPixelFormatRGBA8Unorm, kW, kH, before.data(), 4), b = filled(dev, cb, MTLPixelFormatRGBA8Unorm, kW, kH, now.data(), 4);
                keep_world_frame(cb, in);
                [cb commit];
                [cb waitUntilCompleted];
                WorldFrame world;
                for (int wait = 0; wait < 200 && !(world_frame_at(cb.GPUEndTime, world) && world.done == cb.GPUEndTime); ++wait) [NSThread sleepForTimeInterval:0.005];
                check(world.done == cb.GPUEndTime, "the world's frame is found by its time");
                id<MTLCommandBuffer> second = [queue commandBuffer];
                made = maker.encode(second, mode, a, b, world, 0.1, i == 0);
                if (made) {
                    id<MTLBlitCommandEncoder> enc = [second blitCommandEncoder];
                    [enc copyFromTexture:made sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(kW, kH, 1) toBuffer:back
                        destinationOffset:0 destinationBytesPerRow:kW * 4 destinationBytesPerImage:kW * kH * 4];
                    [enc endEncoding];
                }
                [second commit];
                [second waitUntilCompleted];
                check(second.status == MTLCommandBufferStatusCompleted, "the GPU made it");
                ms = (second.GPUEndTime - second.GPUStartTime) * 1000;
            }
            check(made != nil, "a picture was made");
            const auto* p = static_cast<const std::uint8_t*>(back.contents);
            const std::vector<std::uint8_t> got(p, p + kW * kH * 4);
            const double all = apart(got, truth, 0, 0, kW, kH), still = std::min(apart(before, truth, 0, 0, kW, kH), apart(now, truth, 0, 0, kW, kH));
            const double square = apart(got, truth, 225, 130, 305, 210), emblem = apart(got, truth, 22, 22, 78, 48);
            std::printf("%s: %.2f from the truth (a neighbour %.2f), square %.2f, emblem %.2f, %.2f ms\n", mode == Between::light ? "light" : "MetalFX", all, still, square, emblem, ms);
            check(all < still * 0.5, "closer to the truth than either neighbour");
            check(square < 6, "the square is half way");
            if (mode == Between::light) check(emblem < 1, "what stands still stays");
        }
        std::printf("test_between: %d failed\n", failed);
        return failed ? 1 : 0;
    }
}
