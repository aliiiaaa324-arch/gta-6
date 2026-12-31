// A frame of passes that need each other in part: every step has compute work that goes on from the step before, a pass whose vertices read
// what that work wrote, and pixels that read the target of the pass before. Drawn with barriers that name their stages and with barriers
// that do not: both have to come out right, and the times say what naming them is worth on this GPU.
#include "test_util.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

using namespace gta6rt::gpu;

namespace {
constexpr std::uint32_t kSize = 512, kSteps = 10, kNumbers = 4096 * 4, kUav = 0x8, kTarget = 0x4, kRead = 0x40 | 0x80;

struct Load {
    const char* name;
    std::uint32_t triangles, vertex_loops, pixel_loops, threads, compute_loops;
};

struct Env {
    Device* dev;
    Queue* q;
    std::unique_ptr<ShaderLibrary> lib;
    std::unique_ptr<RootLayout> root;
    std::unique_ptr<RenderPipeline> shape;
    std::unique_ptr<ComputePipeline> number;
    std::unique_ptr<DescriptorHeap> images;
    std::unique_ptr<Heap> arena, heap;
    std::vector<std::unique_ptr<Texture>> targets;
};

void barrier(CommandList& l, Resource* r, std::uint32_t before, std::uint32_t after, std::uint32_t from, std::uint32_t to, bool named) {
    Barrier b;
    b.resource = r;
    b.before = before;
    b.after = after;
    if (named) b.stages_before = from, b.stages_after = to;
    l.barrier(std::span<const Barrier>(&b, 1));
}

// Milliseconds from the submission to the end of the last of `frames`; the target of the last step has to hold the sum of all numbers.
double play(Env& e, const Load& load, bool named, int frames) {
    std::uint32_t expected = 0;
    double ms = 0;
    for (int f = 0; f < frames; ++f) {
        auto* numbers = static_cast<std::uint32_t*>(e.arena->arena()->cpu_pointer());
        for (std::uint32_t i = 0; i < 4096; ++i) numbers[i] = std::uint32_t(f * 7 + 3) % 251;
        std::uint32_t number = std::uint32_t(f * 7 + 3) % 251;
        expected = 0;
        auto l = e.dev->create_command_list(QueueType::direct);
        l->set_root_layout(e.root.get());
        l->set_heap_base(e.arena->host_gpu_address());
        l->set_descriptor_table(0, e.images.get());
        for (std::uint32_t s = 0; s < kSteps; ++s) {
            l->set_compute_pipeline(e.number.get());
            const std::uint32_t c[] = {s * kNumbers, (s + 1) * kNumbers, load.compute_loops, s + 1};
            l->set_user_data(0, c);
            l->dispatch(load.threads / 64, 1, 1);
            number = (number + s + 1) % 251;
            expected = (expected + number) % 251;
            barrier(*l, e.arena->arena(), kUav, kRead, stage::compute, stage::compute | stage::vertices, named);
            const TargetView v{e.targets[s].get(), 0, 0, 0};
            l->set_render_targets(std::span<const TargetView>(&v, 1), nullptr);
            l->set_pipeline(e.shape.get());
            l->set_topology(topology::triangle_list);
            const std::uint32_t u[] = {(s + 1) * kNumbers, load.vertex_loops, load.pixel_loops, s ? s - 1 : ~0u};
            l->set_user_data(0, u);
            l->draw(load.triangles * 3, 1, 0, 0);
            barrier(*l, e.targets[s].get(), kTarget, kRead, stage::pixels, stage::pixels, named);
        }
        CHECK(l->close() == Status::ok, "close");
        CommandList* ls[] = {l.get()};
        const auto t0 = std::chrono::steady_clock::now();
        CHECK(e.q->execute(ls) == Status::ok && e.q->wait_idle(30'000'000'000ull) == Status::ok, "%s: execute", load.name);
        const double one = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ms = f == 0 ? one : std::min(ms, one);
        std::vector<std::uint8_t> px;
        CHECK(test::read_texture(*e.dev, *e.q, *e.targets[kSteps - 1], 4, px), "read");
        std::size_t wrong = 0;
        for (std::size_t i = 0; i < px.size(); i += 4) wrong += px[i] != expected;
        CHECK(!px.empty() && !wrong, "%s, frame %d, stages %s: %zu of %zu pixels are not %u", load.name, f, named ? "named" : "not named", wrong,
              px.size() / 4, expected);
    }
    return ms;
}
}  // namespace

int main() {
    auto dev = gta6rt::metal::create_device();
    if (!dev) return 1;
    test::print_caps(dev->caps());
    auto queue = dev->create_queue(QueueType::direct, "stage order");
    Env e{dev.get(), queue.get(), {}, {}, {}, {}, {}, {}, {}, {}};
    std::string err;
    e.lib = dev->create_library_msl(test::read_file(test::shader_path("stage_order.metal")), MslOptions{}, &err);
    CHECK(e.lib != nullptr, "MSL library: %s", err.c_str());
    if (!e.lib) return test::finish("metal_test_stage_order");
    RootLayoutDesc rd;
    rd.tables = {{0, DescriptorKind::texture}, {1, DescriptorKind::sampler}};
    e.root = dev->create_root_layout(rd);
    RenderPipelineDesc pd;
    pd.vs = {e.lib.get(), "vs_shape"};
    pd.ps = {e.lib.get(), "ps_shape"};
    pd.rt_formats[0] = format::r8g8b8a8_unorm;
    pd.rt_count = 1;
    pd.raster.cull = CullMode::none;
    pd.root = e.root.get();
    pd.mode = CompileMode::eager;
    e.shape = dev->create_render_pipeline(pd);
    CHECK(e.shape->state() == PipelineState::ready, "pipeline: %s", e.shape->error().c_str());
    ComputePipelineDesc cd;
    cd.cs = {e.lib.get(), "cs_number"};
    cd.threads = {64, 1, 1};
    cd.root = e.root.get();
    cd.mode = CompileMode::eager;
    e.number = dev->create_compute_pipeline(cd);
    CHECK(e.number->state() == PipelineState::ready, "kernel: %s", e.number->error().c_str());
    HeapDesc hd;
    hd.size = 1 << 20;
    hd.memory = MemoryKind::shared;
    hd.console_arena = true;
    e.arena = dev->create_heap(hd);
    hd.size = 64 << 20;
    hd.memory = MemoryKind::device_local;
    hd.console_arena = false;
    e.heap = dev->create_heap(hd);
    e.images = dev->create_descriptor_heap({DescriptorKind::texture, 16, "images"});
    for (std::uint32_t s = 0; s < kSteps; ++s) {
        TextureDesc td;
        td.format = format::r8g8b8a8_unorm;
        td.width = td.height = kSize;
        td.usage = usage::render_target | usage::shader_read;
        td.label = "step";
        e.targets.push_back(dev->create_placed_texture(e.heap.get(), std::uint64_t(s) << 22, td));
        CHECK(e.targets.back() != nullptr, "target %u", s);
        if (e.targets.back()) e.images->write_texture(s, e.targets.back().get());
    }
    if (test::failures) return test::finish("metal_test_stage_order");

    const int frames = std::getenv("STAGE_ORDER_FRAMES") ? std::atoi(std::getenv("STAGE_ORDER_FRAMES")) : 6;
    const Load loads[] = {
        {"vertices and pixels", 60000, 60, 400, 4096, 1},
        {"vertices, pixels and compute", 40000, 60, 300, 1 << 17, 600},
        {"mostly compute", 20000, 40, 100, 1 << 18, 900},
        {"small", 2, 1, 1, 4096, 1},
    };
    for (const Load& l : loads) {
        const double all = play(e, l, false, frames), named = play(e, l, true, frames);
        const double again = std::min(all, play(e, l, false, frames)), named_again = std::min(named, play(e, l, true, frames));
        std::printf("%-30s %8.2f ms with everything in turn, %8.2f ms with stages side by side (%.2f times as fast)\n", l.name, again, named_again,
                    again / named_again);
    }
    test::print_stats(dev->stats());
    return test::finish("metal_test_stage_order");
}
