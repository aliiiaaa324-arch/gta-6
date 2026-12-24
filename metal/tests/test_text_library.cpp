// The compiled libraries of MSL text that stay in memory (metal_backend.h, TextLibraryStats): how many are kept under a limit
// and after a memory warning, that a pipeline of one that was let go is built again and computes the same, and what the kept
// ones cost in footprint. The texts are generated: every one is a kernel of its own.

#include "test_util.h"

#include <mach/mach.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>

using namespace gta6rt::gpu;

namespace {

constexpr int kStatements = 900;  // about 100 KB of text a kernel, about what the world's shaders have

std::uint32_t next(std::uint32_t& s) { return s = s * 1664525u + 1013904223u; }

// `kernel n` writes f_n(i) to the buffer at heap_base + user[0]; f_n is a run of integer statements with constants of its own.
std::string kernel_text(std::uint32_t n) {
    std::string t =
        "#include <metal_stdlib>\n"
        "using namespace metal;\n"
        "struct PushBlock { uint user[32]; uint heap_lo; uint heap_hi; uint code_lo; uint code_hi; };\n"
        "constant uint3 gl_WorkGroupSize [[maybe_unused]] = uint3(16u, 1u, 1u);\n"
        "kernel void main0(constant PushBlock& push [[buffer(0)]], uint i [[thread_position_in_grid]])\n"
        "{\n"
        "    device uint* out = (device uint*)(((ulong(push.heap_hi) << 32) | ulong(push.heap_lo)) + ulong(push.user[0]));\n"
        "    uint a = i, b = i * 3u, c = i ^ 7u, d = 1u;\n";
    std::uint32_t s = 0x9e3779b9u ^ (n * 0x01000193u);
    char line[160];
    for (int k = 0; k < kStatements; ++k) {
        static const char* const names = "abcd";
        const char x = names[k & 3], y = names[(k + 1) & 3], z = names[(k + 2) & 3];
        std::snprintf(line, sizeof line,
                      "    %c = (%c * %uu + (%c >> %uu)) ^ ((%c << %uu) + %uu);\n    if (%c > %uu)\n    {\n        %c += push.user[%u] * %uu;\n    }\n",
                      x, x, next(s) | 1u, y, 1 + next(s) % 15, z, 1 + next(s) % 15, next(s), y, next(s), x, 1 + next(s) % 30,
                      next(s) | 1u);
        t += line;
    }
    return t + "    out[i] = a ^ b ^ c ^ d;\n}\n";
}

double footprint_mib() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return double(info.phys_footprint) / 1048576.0;
}

struct Shader {
    std::uint32_t n = 0;
    std::shared_ptr<std::atomic<int>> reads = std::make_shared<std::atomic<int>>(0);
    std::unique_ptr<ShaderLibrary> library;
    std::unique_ptr<ComputePipeline> pipeline;
};

struct Env {
    Device* dev = nullptr;
    Queue* q = nullptr;
    std::unique_ptr<RootLayout> root;
    std::unique_ptr<Heap> arena;
    std::uint8_t* cpu = nullptr;
    std::uint64_t base = 0;
};

Shader shader(Env& e, std::uint32_t n) {
    Shader s;
    s.n = n;
    MslOptions o;
    o.language_minor = 1;
    o.fast_math = true;
    o.text_bytes = kernel_text(n).size();
    o.read = [n, reads = s.reads](std::string& text, std::string*) {
        text = kernel_text(n);
        ++*reads;
        return true;
    };
    s.library = e.dev->create_library_msl({}, o, nullptr);
    return s;
}

void ask(Env& e, Shader& s) {
    ComputePipelineDesc d;
    d.cs = {s.library.get(), "main0"};
    d.threads = {16, 1, 1};
    d.root = e.root.get();
    d.mode = CompileMode::async;
    s.pipeline = e.dev->create_compute_pipeline(d);
}

std::vector<std::uint32_t> run(Env& e, Shader& s) {
    constexpr std::uint32_t kThreads = 256;
    std::memset(e.cpu, 0, kThreads * 4);
    auto l = e.dev->create_command_list(QueueType::compute);
    l->set_root_layout(e.root.get());
    l->set_heap_base(e.base);
    l->set_compute_pipeline(s.pipeline.get());
    std::vector<std::uint32_t> user(32);
    for (std::uint32_t i = 1; i < 32; ++i) user[i] = i * 77u + 5u;
    l->set_user_data(0, user);
    l->dispatch(kThreads / 16, 1, 1);
    CHECK(l->close() == Status::ok, "a list with one dispatch");
    CommandList* ls[] = {l.get()};
    CHECK(e.q->execute(ls) == Status::ok && e.q->wait_idle(30'000'000'000ull) == Status::ok, "the dispatch runs");
    const auto* words = reinterpret_cast<const std::uint32_t*>(e.cpu);
    return {words, words + kThreads};
}

// `count` new kernels, built on the compile threads. Their footprint is measured with the pipelines released, so what is left
// is the libraries; a first round before the measured ones pays for what Metal sets up once.
std::vector<Shader> build(Env& e, std::uint32_t first, std::uint32_t count, const char* what, double* grew) {
    const double before = footprint_mib();
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<Shader> out;
    for (std::uint32_t i = 0; i < count; ++i) out.push_back(shader(e, first + i));
    for (Shader& s : out) ask(e, s);
    std::size_t text = 0;
    for (Shader& s : out) {
        CHECK(s.pipeline->wait() == Status::ok, "kernel %u: %s", s.n, s.pipeline->error().c_str());
        text += kernel_text(s.n).size();
    }
    for (Shader& s : out) s.pipeline.reset();
    *grew = footprint_mib() - before;
    gta6rt::metal::TextLibraryStats st;
    CHECK(gta6rt::metal::text_library_stats(e.dev, &st), "statistics of the text libraries");
    std::printf("%s: %u kernels, %.1f MiB of text, built in %.1f s; kept %llu libraries (%.1f MiB of text), let go %llu, compiled again "
                "%llu; footprint %+.1f MiB\n",
                what, count, double(text) / 1048576.0,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), (unsigned long long)st.kept,
                double(st.kept_bytes) / 1048576.0, (unsigned long long)st.dropped, (unsigned long long)st.compiled_again, *grew);
    return out;
}

}  // namespace

int main() {
    auto dev = gta6rt::metal::create_device();
    if (!dev) return 1;
    Env e;
    e.dev = dev.get();
    auto q = dev->create_queue(QueueType::compute, "text libraries");
    e.q = q.get();
    e.root = dev->create_root_layout(RootLayoutDesc{});
    HeapDesc hd;
    hd.size = 1 << 20;
    hd.memory = MemoryKind::shared;
    hd.console_arena = true;
    e.arena = dev->create_heap(hd);
    CHECK(e.arena && e.arena->arena(), "arena");
    if (!e.arena || !e.arena->arena()) return test::finish("metal_test_text_library");
    e.cpu = static_cast<std::uint8_t*>(e.arena->arena()->cpu_pointer());
    e.base = e.arena->host_gpu_address();

    constexpr std::uint32_t kCount = 48;
    constexpr std::uint64_t kAll = ~0ull;
    double grew = 0;
    gta6rt::metal::TextLibraryStats st;
    CHECK(gta6rt::metal::text_library_stats(e.dev, &st) && st.limit_bytes == 64ull << 20 && !st.kept, "64 MiB of text by default");
    CHECK(gta6rt::metal::set_text_library_limit(e.dev, kAll), "the limit is set");
    build(e, 1'000'000, 12, "first round, thrown away", &grew);
    gta6rt::metal::text_library_stats(e.dev, &st);
    CHECK(!st.kept && !st.kept_bytes, "a library that ends leaves the list: %llu kept", (unsigned long long)st.kept);

    double kept_all = 0, kept_few = 0;
    {
        auto all = build(e, 0, kCount, "all kept", &kept_all);
        gta6rt::metal::text_library_stats(e.dev, &st);
        CHECK(st.kept == kCount && !st.dropped, "%llu kept, %llu let go", (unsigned long long)st.kept, (unsigned long long)st.dropped);
        const double before = footprint_mib();
        dev->simulate_memory_pressure(MemoryPressure::warning);
        gta6rt::metal::text_library_stats(e.dev, &st);
        std::printf("a memory warning: kept %llu, let go %llu; footprint %+.1f MiB\n", (unsigned long long)st.kept,
                    (unsigned long long)st.dropped, footprint_mib() - before);
        CHECK(st.kept == 12 && st.dropped == kCount - 12, "a memory warning leaves the newest 12: %llu kept", (unsigned long long)st.kept);
    }

    const std::uint64_t limit = kernel_text(0).size() * 16;
    CHECK(gta6rt::metal::set_text_library_limit(e.dev, limit), "the limit is set");
    {
        auto few = build(e, 1000, kCount, "16 kept", &kept_few);
        gta6rt::metal::text_library_stats(e.dev, &st);
        CHECK(st.kept >= 12 && st.kept <= 17 && st.kept_bytes <= limit, "%llu kept (%llu bytes) with room for 16",
              (unsigned long long)st.kept, (unsigned long long)st.kept_bytes);
        for (Shader& s : few) CHECK(s.reads->load() == 1, "kernel %u was compiled %d times", s.n, s.reads->load());

        // The first kernels were let go: a new pipeline of one reads its text again and computes what a library that was
        // compiled for it alone does.
        const std::uint64_t again = st.compiled_again;
        for (std::uint32_t i = 0; i < 4; ++i) {
            ask(e, few[i]);
            CHECK(few[i].pipeline->wait() == Status::ok, "kernel %u again: %s", few[i].n, few[i].pipeline->error().c_str());
            CHECK(few[i].reads->load() == 2, "kernel %u read %d times", few[i].n, few[i].reads->load());
            Shader fresh = shader(e, few[i].n);
            ask(e, fresh);
            CHECK(fresh.pipeline->wait() == Status::ok, "kernel %u alone", few[i].n);
            const auto got = run(e, few[i]), want = run(e, fresh);
            CHECK(got == want && std::count(got.begin(), got.end(), got[0]) < 200, "kernel %u computes the same after it was let go",
                  few[i].n);
        }
        gta6rt::metal::text_library_stats(e.dev, &st);
        CHECK(st.compiled_again == again + 4, "%llu compiled again", (unsigned long long)(st.compiled_again - again));
        const std::uint64_t dropped = st.dropped;
        ask(e, few[0]);
        CHECK(few[0].pipeline->wait() == Status::ok && few[0].reads->load() == 2, "one that is still kept is not compiled again");
        gta6rt::metal::text_library_stats(e.dev, &st);
        CHECK(st.dropped == dropped, "and lets nothing go");
    }
    std::printf("footprint of %u compiled texts: %.1f MiB with all kept, %.1f MiB with 16 kept\n", kCount, kept_all, kept_few);
    return test::finish("metal_test_text_library");
}
