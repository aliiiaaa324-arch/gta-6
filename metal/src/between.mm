#include "between.h"

#include <gta6rt_metal/compile_again.h>
#include <gta6rt_metal/own_programs.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <memory>
#include <mutex>

// MetalFX's frame interpolator as the iOS 26 SDK declares it. The app is built with an earlier one and asks for the class by name.
@protocol GTA6RTFrameInterpolator <NSObject>
@property(nonatomic, readonly) MTLTextureUsage colorTextureUsage, outputTextureUsage, depthTextureUsage, motionTextureUsage;
@property(nonatomic, retain) id<MTLTexture> colorTexture, prevColorTexture, depthTexture, motionTexture, outputTexture;
@property(nonatomic) float motionVectorScaleX, motionVectorScaleY, deltaTime, nearPlane, farPlane, fieldOfView, aspectRatio, jitterOffsetX, jitterOffsetY;
@property(nonatomic) BOOL shouldResetHistory;
@property(nonatomic, getter=isDepthReversed) BOOL depthReversed;
- (void)encodeToCommandBuffer:(id<MTLCommandBuffer>)commandBuffer;
@end
@protocol GTA6RTFrameInterpolatorDescriptor <NSObject>
@property(nonatomic) MTLPixelFormat colorTextureFormat, outputTextureFormat, depthTextureFormat, motionTextureFormat;
@property(nonatomic) NSUInteger inputWidth, inputHeight, outputWidth, outputHeight;
- (id<GTA6RTFrameInterpolator>)newFrameInterpolatorWithDevice:(id<MTLDevice>)device;
@end
@protocol GTA6RTFrameInterpolatorClass <NSObject>
+ (BOOL)supportsDevice:(id<MTLDevice>)device;
@end

namespace gta6rt::metal {

namespace {

const char* kSource = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct Inputs { float2 scale; uint2 size; };
template <class Depth>
static void keep(Depth depth, texture2d<float, access::read> motion, texture2d<float, access::write> depth_out,
                 texture2d<float, access::write> motion_out, constant Inputs& p, uint2 at) {
    if (any(at >= p.size)) return;
    depth_out.write(float4(depth.read(at)), at);
    const float2 m = motion.read(at).xy * p.scale;
    motion_out.write(float4(select(float2(0), m, isfinite(m)), 0, 0), at);
}
kernel void keep_depth(depth2d<float, access::read> depth [[texture(0)]], texture2d<float, access::read> motion [[texture(1)]],
                       texture2d<float, access::write> depth_out [[texture(2)]], texture2d<float, access::write> motion_out [[texture(3)]],
                       constant Inputs& p [[buffer(0)]], uint2 at [[thread_position_in_grid]]) { keep(depth, motion, depth_out, motion_out, p, at); }
struct Red {
    texture2d<float, access::read> t;
    float read(uint2 at) const { return t.read(at).x; }
};
kernel void keep_red(texture2d<float, access::read> depth [[texture(0)]], texture2d<float, access::read> motion [[texture(1)]],
                     texture2d<float, access::write> depth_out [[texture(2)]], texture2d<float, access::write> motion_out [[texture(3)]],
                     constant Inputs& p [[buffer(0)]], uint2 at [[thread_position_in_grid]]) { keep(Red{depth}, motion, depth_out, motion_out, p, at); }

struct Middle { uint reversed; };
constexpr sampler smooth(filter::linear, address::clamp_to_edge);

// Where the nearest thing around `uv` was in the frame before, as a part of the picture.
static float2 way(texture2d<float> motion, texture2d<float> depth, float2 uv, constant Middle& p) {
    const int2 size(motion.get_width(), motion.get_height()), at = int2(uv * float2(size));
    int2 best = clamp(at, int2(0), size - 1);
    float nearest = p.reversed ? -1.0 : 2.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            const int2 q = clamp(at + int2(x, y), int2(0), size - 1);
            const float d = depth.read(uint2(q)).x;
            if (p.reversed ? d > nearest : d < nearest) nearest = d, best = q;
        }
    return motion.read(uint2(best)).xy / float2(size);
}
static float4 one(texture2d<float> t, float2 uv) {
    const int2 size(t.get_width(), t.get_height());
    return t.read(uint2(clamp(int2(uv * float2(size)), int2(0), size - 1)));
}
constant float2 kAround[] = {{0.012, 0.021}, {-0.012, 0.021}, {0.012, -0.021}, {-0.012, -0.021}, {0.036, 0}, {-0.036, 0}, {0, 0.064}, {0, -0.064}};
static float apart(float3 a, float3 b) { const float3 d = abs(a - b); return max(d.x, max(d.y, d.z)); }
static bool inside(float2 uv) { return all(uv >= 0.0) && all(uv <= 1.0); }

kernel void middle(texture2d<float> before [[texture(0)]], texture2d<float> now [[texture(1)]], texture2d<float> motion [[texture(2)]],
                   texture2d<float> depth [[texture(3)]], texture2d<float, access::write> out [[texture(4)]], constant Middle& p [[buffer(0)]],
                   uint2 at [[thread_position_in_grid]]) {
    const uint2 size(out.get_width(), out.get_height());
    if (any(at >= size)) return;
    const float2 uv = (float2(at) + 0.5) / float2(size);
    // What is here in the middle is half its way on in the frame now: found by going there and looking how far it came.
    float2 m = way(motion, depth, uv, p);
    float nearest = one(depth, uv - 0.5 * m).x;
    m = way(motion, depth, uv - 0.5 * m, p);
    // Something nearer that comes over this place moves otherwise than what is here now: its movement is asked for around.
    const float2 world(motion.get_width(), motion.get_height());
    for (int i = 0; i < 8; ++i) {
        const float2 texels = one(motion, uv + kAround[i]).xy, other = texels / world, there = uv - 0.5 * other, wrong = abs(one(motion, there).xy - texels);
        const float d = one(depth, there).x;
        if ((p.reversed ? d > nearest : d < nearest) && max(wrong.x, wrong.y) < 0.5) nearest = d, m = other;
    }
    const float2 to = uv - 0.5 * m, from = uv + 0.5 * m;
    const float4 a = before.sample(smooth, from, level(0)), b = now.sample(smooth, to, level(0));
    const float4 a0 = before.sample(smooth, uv, level(0)), b0 = now.sample(smooth, uv, level(0));
    float4 c = mix(a, b, 0.5);
    if (!inside(to)) c = a;
    else if (!inside(from)) c = b;
    else c = mix(c, b, smoothstep(0.08, 0.25, apart(a.rgb, b.rgb)));  // it was hidden, or is now: the newer picture
    // What stands still in both pictures while the world moves is drawn over it.
    const float still = 1.0 - smoothstep(0.01, 0.03, apart(a0.rgb, b0.rgb));
    out.write(mix(c, mix(a0, b0, 0.5), still), at);
}
)MSL";
const OwnProgram kBetween("between", "Makes a picture between two of the game's (frame generation, the light way)", kSource, 0, true);

struct Programs {
    id<MTLComputePipelineState> keep_depth = nil, keep_red = nil, middle = nil;
};
const Programs& programs(id<MTLDevice> device) {
    static Programs all;
    static std::once_flag once;
    std::call_once(once, [&] {
        std::string why;
        NSError* error = nil;
        id<MTLLibrary> lib = kBetween.library([&](const char* text, std::string* w) {
            id<MTLLibrary> l = compile_again([&](NSError** e) { return [device newLibraryWithSource:@(text) options:nil error:e]; }, &error);
            if (!l && error) *w = error.localizedDescription.UTF8String;
            return l;
        }, &why);
        const auto make = [&](NSString* name) -> id<MTLComputePipelineState> {
            id<MTLFunction> f = [lib newFunctionWithName:name];
            return f ? [device newComputePipelineStateWithFunction:f error:&error] : nil;
        };
        if (lib) all = {make(@"keep_depth"), make(@"keep_red"), make(@"middle")};
        if (!all.keep_depth || !all.keep_red || !all.middle)
            std::fprintf(stderr, "[metal] pictures in between: no programs: %s\n", lib && error ? error.localizedDescription.UTF8String : why.c_str());
    });
    return all;
}

id<MTLTexture> texture(id<MTLDevice> device, MTLPixelFormat format, NSUInteger width, NSUInteger height, NSString* label) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
    d.storageMode = MTLStorageModePrivate;
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
    id<MTLTexture> t = [device newTextureWithDescriptor:d];
    t.label = label;
    return t;
}

void dispatch(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pso, NSUInteger width, NSUInteger height) {
    const NSUInteger w = pso.threadExecutionWidth, h = pso.maxTotalThreadsPerThreadgroup / w;
    [enc setComputePipelineState:pso];
    [enc dispatchThreadgroups:MTLSizeMake((width + w - 1) / w, (height + h - 1) / h, 1) threadsPerThreadgroup:MTLSizeMake(w, h, 1)];
}

std::atomic<int>& mode() {
    static std::atomic<int> m{[] {
        const char* v = std::getenv("GTA6RT_METAL_BETWEEN");
        return v && (*v == '1' || *v == '2') ? *v - '0' : 0;
    }()};
    return m;
}

std::atomic<int>& floor_fps() {
    static std::atomic<int> f{[] {
        const char* v = std::getenv("GTA6RT_METAL_BETWEEN_FLOOR");
        const int n = v ? std::atoi(v) : 0;
        return n > 0 && n <= 120 ? n : 0;
    }()};
    return f;
}

struct World {
    std::mutex mutex;
    std::array<WorldFrame, 6> ring;  // more than are ever on their way to the display
    std::uint64_t count = 0;
};
World& world() {
    static World w;
    return w;
}

}  // namespace

Between between_mode() { return Between(mode().load(std::memory_order_relaxed)); }
void set_between_mode(Between m) { mode().store(int(m), std::memory_order_relaxed); }
int between_floor() { return floor_fps().load(std::memory_order_relaxed); }
void set_between_floor(int fps) { floor_fps().store(fps > 0 && fps <= 120 ? fps : 0, std::memory_order_relaxed); }

void keep_world_frame(id<MTLCommandBuffer> cb, const WorldInputs& in) {
    if (between_mode() == Between::off || !in.depth || !in.motion || !in.width || !in.height) return;
    const Programs& p = programs(cb.device);
    if (!p.keep_depth || !p.keep_red || !p.middle) return;
    World& w = world();
    std::uint64_t number;
    WorldFrame f;
    {
        std::lock_guard lock(w.mutex);
        number = ++w.count;
        WorldFrame& slot = w.ring[number % w.ring.size()];
        slot.done = 0;
        if (!slot.depth || slot.depth.width != in.width || slot.depth.height != in.height) {
            slot.depth = texture(cb.device, MTLPixelFormatR32Float, in.width, in.height, @"world depth");
            slot.motion = texture(cb.device, MTLPixelFormatRG16Float, in.width, in.height, @"world motion");
        }
        slot.near_plane = in.near_plane, slot.far_plane = in.far_plane, slot.fov_y = in.fov_y;
        slot.reset = in.reset, slot.depth_reversed = in.depth_reversed, slot.number = number;
        f = slot;
    }
    if (!f.depth || !f.motion) return;
    const MTLPixelFormat d = in.depth.pixelFormat;
    const bool red = d == MTLPixelFormatR32Float || d == MTLPixelFormatR16Unorm || d == MTLPixelFormatR16Float;
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    enc.label = @"pictures in between: what the title says of its world";
    const struct { float scale[2]; std::uint32_t size[2]; } params = {{in.scale_x, in.scale_y}, {in.width, in.height}};
    [enc setTexture:in.depth atIndex:0];
    [enc setTexture:in.motion atIndex:1];
    [enc setTexture:f.depth atIndex:2];
    [enc setTexture:f.motion atIndex:3];
    [enc setBytes:&params length:sizeof params atIndex:0];
    dispatch(enc, red ? p.keep_red : p.keep_depth, in.width, in.height);
    [enc endEncoding];
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        if (done.status == MTLCommandBufferStatusError) return;
        World& all = world();
        std::lock_guard lock(all.mutex);
        WorldFrame& slot = all.ring[number % all.ring.size()];
        if (slot.number == number) slot.done = done.GPUEndTime;
    }];
}

bool world_frame_at(double time, WorldFrame& out) {
    World& w = world();
    std::lock_guard lock(w.mutex);
    const WorldFrame* best = nullptr;
    for (const WorldFrame& f : w.ring)
        if (f.done > 0 && f.done <= time && (!best || f.number > best->number)) best = &f;
    if (best) out = *best;
    return best != nullptr;
}

struct BetweenMaker::Impl {
    id<MTLDevice> device;
    id<GTA6RTFrameInterpolator> interpolator = nil;
    std::string made_for;
    bool refused = false;
    id<MTLTexture> out = nil;
    Between last = Between::off;

    // Its class says whether this GPU can do it; a size or a format may still be refused.
    bool ready(id<MTLTexture> now, const WorldFrame& w) {
        if (refused) return false;
        char key[96];
        std::snprintf(key, sizeof key, "%lux%lu format %lu, world %lux%lu", (unsigned long)now.width, (unsigned long)now.height,
                      (unsigned long)now.pixelFormat, (unsigned long)w.depth.width, (unsigned long)w.depth.height);
        if (interpolator && made_for == key) return true;
        interpolator = nil;
        dlopen("/System/Library/Frameworks/MetalFX.framework/MetalFX", RTLD_LAZY);
        Class c = NSClassFromString(@"MTLFXFrameInterpolatorDescriptor");
        const char* why = "this system has none (it came with iOS 26)";
        if (c && ![(Class<GTA6RTFrameInterpolatorClass>)c supportsDevice:device]) why = "this GPU cannot do it";
        else if (c) {
            id<GTA6RTFrameInterpolatorDescriptor> d = [c new];
            d.colorTextureFormat = d.outputTextureFormat = now.pixelFormat;
            d.depthTextureFormat = MTLPixelFormatR32Float;
            d.motionTextureFormat = MTLPixelFormatRG16Float;
            d.inputWidth = w.depth.width, d.inputHeight = w.depth.height;
            d.outputWidth = now.width, d.outputHeight = now.height;
            @try {
                interpolator = [d newFrameInterpolatorWithDevice:device];
            } @catch (NSException* e) {
                interpolator = nil;
            }
            why = "it does not take these pictures";
        }
        const MTLTextureUsage ours = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
        if (interpolator && ((interpolator.colorTextureUsage | interpolator.outputTextureUsage | interpolator.depthTextureUsage | interpolator.motionTextureUsage) & ~ours)) {
            interpolator = nil;
            why = "it asks for another kind of texture";
        }
        refused = !interpolator;
        if (refused) std::fprintf(stderr, "[metal] pictures in between: MetalFX's frame interpolator is not there (%s: %s); the light way is taken\n", key, why);
        else std::fprintf(stderr, "[metal] pictures in between by MetalFX's frame interpolator, %s\n", key);
        made_for = key;
        return !refused;
    }

    void settle(id<MTLTexture> before, id<MTLTexture> now, const WorldFrame& w, double seconds, bool from_new) {
        id<GTA6RTFrameInterpolator> i = interpolator;
        const float degrees = w.fov_y * 57.29578f;
        i.colorTexture = now;
        i.prevColorTexture = before;
        i.depthTexture = w.depth;
        i.motionTexture = w.motion;
        i.outputTexture = out;
        i.motionVectorScaleX = i.motionVectorScaleY = 1;  // keep_world_frame() has applied the title's
        i.jitterOffsetX = i.jitterOffsetY = 0;            // the pictures are the upscaled ones
        i.deltaTime = float(seconds);
        i.nearPlane = std::isfinite(w.near_plane) && w.near_plane > 0 && w.near_plane < 1000 ? w.near_plane : 0.1f;
        i.farPlane = std::isfinite(w.far_plane) && w.far_plane > i.nearPlane && w.far_plane < 1e6f ? w.far_plane : 1000.0f;
        i.fieldOfView = degrees > 1 && degrees < 179 ? degrees : 60.0f;
        i.aspectRatio = float(now.width) / float(now.height);
        i.depthReversed = w.depth_reversed;
        i.shouldResetHistory = from_new;
    }
};

BetweenMaker::BetweenMaker(id<MTLDevice> device) : impl_(std::make_unique<Impl>()) { impl_->device = device; }
BetweenMaker::~BetweenMaker() = default;
Between BetweenMaker::last_way() const { return impl_->last; }

id<MTLTexture> BetweenMaker::encode(id<MTLCommandBuffer> cb, Between mode, id<MTLTexture> before, id<MTLTexture> now, const WorldFrame& w, double seconds,
                                    bool new_history) {
    Impl& s = *impl_;
    if (mode == Between::off || !before || !now || !w.depth || !w.motion) return nil;
    if (before.width != now.width || before.height != now.height || before.pixelFormat != now.pixelFormat) return nil;
    if (!s.out || s.out.width != now.width || s.out.height != now.height || s.out.pixelFormat != now.pixelFormat)
        s.out = texture(s.device, now.pixelFormat, now.width, now.height, @"picture in between");
    if (!s.out) return nil;
    const Between by = mode == Between::metalfx && s.ready(now, w) ? Between::metalfx : Between::light;
    const bool fresh = by != s.last;
    s.last = by;
    if (by == Between::metalfx) {
        s.settle(before, now, w, seconds, new_history || fresh);
        [s.interpolator encodeToCommandBuffer:cb];
        return s.out;
    }
    const Programs& p = programs(s.device);
    if (!p.middle) return nil;
    const std::uint32_t reversed = w.depth_reversed;
    id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
    enc.label = @"picture in between";
    id<MTLTexture> const all[] = {before, now, w.motion, w.depth, s.out};
    for (NSUInteger i = 0; i < 5; ++i) [enc setTexture:all[i] atIndex:i];
    [enc setBytes:&reversed length:sizeof reversed atIndex:0];
    dispatch(enc, p.middle, now.width, now.height);
    [enc endEncoding];
    return s.out;
}

}  // namespace gta6rt::metal
