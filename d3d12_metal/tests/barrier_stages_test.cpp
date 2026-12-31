// The table of barrier_stages.h. Plain C++: runs on Linux, macOS and in CI's host tests.
#include "barrier_stages.h"

#include <cstdio>

using namespace leonida;
namespace d = d3d12_sync;
namespace g = gta6rt::gpu::stage;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) ++g_failed, std::printf("line %d: %s\n", __LINE__, #c); } while (0)

int main() {
    const auto is = [](std::uint32_t before, std::uint32_t after, std::uint32_t b, std::uint32_t a) {
        const BarrierStages s = barrier_stages(before, after);
        return s.before == b && s.after == a;
    };
    CHECK(stage_order_of(nullptr) && stage_order_of("") && stage_order_of("1") && !stage_order_of("0"));
    CHECK(is(d::render_target, d::pixel_shading, g::pixels, g::pixels));
    CHECK(is(d::render_target | d::depth_stencil, d::compute_shading, g::pixels, g::compute));
    CHECK(is(d::compute_shading, d::vertex_shading, g::compute, g::vertices));
    CHECK(is(d::copy, d::draw, g::compute, g::every));
    CHECK(is(d::compute_shading, d::execute_indirect, g::compute, g::vertices | g::compute));
    CHECK(is(d::compute_shading, d::index_input | d::vertex_shading, g::compute, g::vertices | g::compute));
    CHECK(is(d::clear_unordered_access_view, d::pixel_shading, g::pixels | g::compute, g::pixels));
    // Nothing named before: all of it. Nothing after: nothing waits. A split's second half: all that came before.
    CHECK(is(d::none, d::render_target, g::every, g::pixels));
    CHECK(is(d::render_target, d::none, g::pixels, 0));
    CHECK(is(d::split, d::pixel_shading, g::every, g::pixels));
    CHECK(is(d::all, d::all, g::every, g::every));
    // One unknown bit is enough to wait for everything, with whatever else is named.
    for (unsigned bit = 0; bit < 32; ++bit) {
        const std::uint32_t s = 1u << bit;
        const bool known = (s >= d::draw && s <= d::non_pixel_shading) || s == d::clear_unordered_access_view;
        CHECK(known ? stages_of(s) != 0 : stages_of(s) == g::every);
        if (!known) CHECK(stages_of(s | d::pixel_shading) == g::every);
        for (unsigned other = 0; other < 32; ++other) {
            const std::uint32_t o = 1u << other;
            CHECK((stages_of(s | o) & (stages_of(s) | stages_of(o))) == (stages_of(s) | stages_of(o)));
        }
    }
    namespace s = d3d12_state;
    CHECK(stages_of_state(s::common) == g::every && stages_of_state(s::unordered_access) == g::every);
    CHECK(stages_of_state(s::render_target) == g::pixels && stages_of_state(s::pixel_shader_resource) == g::pixels);
    CHECK(stages_of_state(s::non_pixel_shader_resource) == (g::vertices | g::compute) && stages_of_state(s::generic_read) == g::every);
    CHECK(stages_of_state(s::copy_dest) == g::compute && stages_of_state(s::copy_dest | 1u << 30) == g::every);
    std::printf("barrier_stages_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
