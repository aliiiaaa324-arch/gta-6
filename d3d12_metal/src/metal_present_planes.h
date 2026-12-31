#pragma once

// Stands in for d3d12_vulkan/src/vulkan_present.h in this module (clang VFS overlay, CMakeLists.txt): the plane
// structs xbox_present.cpp fills, copied unchanged from that header (ORIGIN.md), and the Metal presenter instead of
// VulkanPresenter.

#include "metal_context.h"

#include <gta6rt_metal/frames_ahead.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace leonida {

struct PresentRect {
    std::int32_t left, top, right, bottom;
};

struct PresentPlane {
    ResourceId source{};
    PresentRect source_rect{};
    bool has_source_rect = false;
    float dest[4] = {0, 0, 1, 1};
    bool point_filter = false;
    bool hdr10 = false;
    bool straight_alpha = false;
};

struct PresentPlanes {
    PresentPlane plane[2];
    std::uint32_t count = 1;
    float sdr_white_nits = 203.0f;
    enum class SdrEotf : std::uint32_t { srgb = 0, gamma22 = 1 };
    SdrEotf sdr_eotf = SdrEotf::srgb;
    float hdr_peak_nits = 1000.0f;
};

// Puts textures of the device on screen through a gpu::Swapchain on the window's CAMetalLayer (ADAPTER.md section 3).
class MetalPresenter {
public:
    MetalPresenter(MetalContext& context, MetalQueue& queue, void* layer, std::function<bool(std::uint32_t&, std::uint32_t&)> extent);
    ~MetalPresenter();
    bool ok() const { return swapchain_ != nullptr; }

    // `source` is a colour texture; rect (when not null) is the part of it shown. Returns a D3D12/DXGI HRESULT value.
    // `pin` keeps the textures for a present that waits for its turn.
    std::int32_t present(ResourceId source, std::uint32_t sync_interval, const PresentRect* rect, const MetalQueue::PinFn& pin = {});
    std::int32_t present_blank(std::uint32_t sync_interval);
    std::int32_t present_planes(const PresentPlanes& planes, std::uint32_t sync_interval, const MetalQueue::PinFn& pin = {});
    // The title's queue whose operation the next presents are, by the thread that presents; null: none is known.
    void set_queue(MetalQueue* queue) { title_queue_ = queue; }
    void set_abort(std::function<bool()> abort);
    // The title's wait for the turn of its picture `token` ended: it begins to make it now. The present after presenting(token) is that one's.
    void frame_started(std::uint64_t token);
    void presenting(std::uint64_t token) { presenting_ = token; }
    // Until fewer than `most` presented pictures wait for the GPU, for at most `longest_ms` (frames_ahead.h); 0: at once.
    void wait_frames_below(std::uint32_t most, std::uint32_t longest_ms);
    bool read_back(std::vector<std::uint8_t>& rgba, std::uint32_t& width, std::uint32_t& height);
    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }
    std::uint64_t presented() const { return presented_; }
    std::uint64_t composed() const { return composed_; }
    double display_refresh_hz() const { return display_refresh_hz_; }
    std::uint64_t display_wait_us() const { return display_wait_us_; }

private:
    struct Turn {
        gpu::Fence* done = nullptr;  // has `value` once the work before the present is done; null: everything submitted so far
        std::uint64_t value = 0;
    };
    bool ensure_swapchain();
    void note_display();
    std::int32_t submit(const gpu::PresentDesc& desc, const Turn& turn);
    void after_present();
    std::int32_t present_planes_now(const PresentPlanes& planes, std::uint32_t sync_interval, const Turn& turn,
                                    const std::shared_ptr<gpu::FramesAhead::Frame>& frame);
    std::shared_ptr<gpu::FramesAhead::Frame> new_frame();  // for the picture that is being presented
    std::int32_t in_turn(std::function<std::int32_t(const Turn&)> compose, const MetalQueue::PinFn& pin);
    struct Order;
    std::shared_ptr<Order> order_;  // a call left in the title's queue keeps it
    MetalQueue* title_queue_ = nullptr;
    std::uint64_t zeroed_seen_ = 0;
    std::atomic<double> display_refresh_hz_{0};
    std::atomic<std::uint64_t> display_wait_us_{0};
    std::uint64_t swapchain_wait_us_ = 0;

    MetalContext& context_;
    MetalQueue& queue_;
    void* layer_;
    std::function<bool(std::uint32_t&, std::uint32_t&)> extent_;
    std::function<bool()> abort_;
    std::unique_ptr<gpu::Swapchain> swapchain_;
    std::unique_ptr<gpu::Texture> black_;
    std::atomic<std::uint32_t> width_{0}, height_{0};
    std::atomic<std::uint64_t> presented_{0}, composed_{0};
    gpu::FramesAhead ahead_;
    std::mutex started_mutex_;
    std::array<std::pair<std::uint64_t, double>, 16> started_{};  // the title's tokens and when it began them, seconds
    std::size_t started_next_ = 0;
    std::atomic<std::uint64_t> presenting_{0};
    struct Dump;
    std::unique_ptr<Dump> dump_;
    struct Check;
    std::unique_ptr<Check> check_;
    void check_plane(gpu::Texture* source);
};

}  // namespace leonida
