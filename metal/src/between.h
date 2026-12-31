// A picture between two of the title's own ("frame generation"): MetalFX's frame interpolator, which works with a trained network, on
// systems and chips that have it (iOS 26), and otherwise one compute pass of ours that moves both neighbours half way along the title's
// motion. Only the world is moved; the title's interface, a plane of its own, stands as it is. Objective-C++ only.
#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <memory>
#include <string>

namespace gta6rt::metal {

enum class Between : int { off, metalfx, light };
Between between_mode();  // GTA6RT_METAL_BETWEEN=0, 1 or 2 at the start, set_between_mode() from then on
void set_between_mode(Between mode);
// Fewer of the title's pictures a second than this, and none are made (pair_pace.h, PairFloor); nor on a phone that is critically hot then.
// 0: always. GTA6RT_METAL_BETWEEN_FLOOR at the start, set_between_floor() from then on.
int between_floor();
void set_between_floor(int fps);

// What the title said about one frame of its world, with copies of its depth (R32Float) and its motion (RG16Float: from where a texel is
// to where it was in the frame before, in texels of the drawn size, y down).
struct WorldFrame {
    id<MTLTexture> depth = nil, motion = nil;
    float near_plane = 0, far_plane = 0, fov_y = 0;  // radians
    bool reset = false, depth_reversed = true;
    std::uint64_t number = 0;
    double done = 0;  // when the GPU had finished it, seconds; 0: not yet
};

// The upscale stage has all that at hand (d3d12_metal/upscale/src/metal_stage.mm): the copies go into its command buffer `cb`.
struct WorldInputs {
    id<MTLTexture> depth = nil, motion = nil;
    std::uint32_t width = 0, height = 0;
    float scale_x = 1, scale_y = 1, near_plane = 0, far_plane = 0, fov_y = 0;
    bool reset = false, depth_reversed = true;
};
void keep_world_frame(id<MTLCommandBuffer> cb, const WorldInputs& in);
bool world_frame_at(double time, WorldFrame& out);  // the newest one that was done by then

class BetweenMaker {
public:
    explicit BetweenMaker(id<MTLDevice> device);
    ~BetweenMaker();
    // The picture in the middle of `before` and `now`, which are of one size and format, or nil. `seconds` lie between the two.
    id<MTLTexture> encode(id<MTLCommandBuffer> cb, Between mode, id<MTLTexture> before, id<MTLTexture> now, const WorldFrame& world, double seconds,
                          bool new_history);
    Between last_way() const;  // by which the last picture was made: MetalFX may be refused and the light way taken

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace gta6rt::metal
