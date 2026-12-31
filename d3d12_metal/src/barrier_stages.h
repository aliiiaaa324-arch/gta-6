// The stages a title's enhanced barrier (D3D12_BARRIER_SYNC) names, as the Metal layer orders them (gpu::stage). Without them every barrier
// holds all that comes after it until all that came before it is over. Plain C++, checked by tests/barrier_stages_test.cpp.
// GTA6RT_METAL_STAGE_ORDER: 1 (default) uses them, 0 does not.
#pragma once

#include "command_list.h"
#include "gta6rt_metal/gpu.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace leonida {

struct BarrierStages {
    std::uint32_t before = gta6rt::gpu::stage::every, after = gta6rt::gpu::stage::every;
};

inline bool stage_order_of(const char* v) { return !v || std::strcmp(v, "0"); }

// Index buffers and indirect arguments are read by compute passes that run ahead of the draws, and a UAV is cleared by a compute pass, a
// copy or a draw.
inline std::uint32_t stages_of(std::uint32_t sync) {
    namespace d = d3d12_sync;
    namespace g = gta6rt::gpu::stage;
    struct Part {
        std::uint32_t sync, stages;
    };
    static constexpr Part kParts[] = {
        {d::draw | d::all_shading, g::vertices | g::pixels | g::compute},
        {d::index_input | d::execute_indirect | d::non_pixel_shading, g::vertices | g::compute},
        {d::vertex_shading, g::vertices},
        {d::pixel_shading | d::depth_stencil | d::render_target, g::pixels},
        {d::compute_shading | d::raytracing | d::copy, g::compute},
        {d::resolve | d::clear_unordered_access_view, g::pixels | g::compute},
    };
    std::uint32_t stages = 0;
    for (const Part& p : kParts) {
        if (sync & p.sync) stages |= p.stages;
        sync &= ~p.sync;
    }
    return sync ? g::every : stages;  // ALL, and what is not known here
}

// The same for the states of an older barrier (D3D12_RESOURCE_STATES), which say less.
inline std::uint32_t stages_of_state(std::uint32_t state) {
    namespace d = d3d12_state;
    namespace g = gta6rt::gpu::stage;
    std::uint32_t stages = 0;
    const auto part = [&](std::uint32_t states, std::uint32_t s) {
        if (state & states) stages |= s;
        state &= ~states;
    };
    if (state == d::common) return g::every;
    part(d::index_buffer | d::indirect_argument | d::non_pixel_shader_resource, g::vertices | g::compute);
    part(d::render_target | d::depth_write | d::depth_read | d::pixel_shader_resource, g::pixels);
    part(d::copy_dest | d::copy_source, g::compute);
    part(d::resolve_dest | d::resolve_source, g::pixels | g::compute);
    return state ? g::every : stages;
}

// NONE before: all that came earlier is waited for, since other resources may have used that memory until now. NONE after: whoever uses the
// resource next says so with a barrier of its own, and the end of the submission orders everything. SPLIT before: the half that named the
// earlier work was dropped (command_list.h).
inline BarrierStages barrier_stages(std::uint32_t sync_before, std::uint32_t sync_after) {
    BarrierStages s;
    if (sync_before != d3d12_sync::none && !(sync_before & d3d12_sync::split)) s.before = stages_of(sync_before);
    s.after = stages_of(sync_after);
    return s;
}

}  // namespace leonida
