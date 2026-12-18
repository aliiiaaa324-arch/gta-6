// Host-only test of the pipeline state stream walker and of the root signature patch the arm64 build makes to a stream before the
// host reads it (portable/shims/d3d12_xs_pso_walk.h). Streams are built from the same shapes the SDK's d3dx12 helpers use (a type
// word, the payload at its natural alignment, each entry 8-aligned), with the real d3d12.h structs, so the walker is checked
// against the layout the compiler gives, not against its own assumptions. No pointer is ever called through.
//
// Build (the d3d12.h of the COM tables test works as it is; C++20 for <span>):
//   clang++ -std=c++20 -w -include $D/wsl/winadapter.h -I/tmp/dx -I$D/wsl/stubs -I$D -I$D/directx -Iportable/shims \
//       shims_core/tests/pso_walk_test.cpp -o /tmp/pso_walk_test
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <d3d12.h>

#include "d3d12_xs_pso_walk.h"

namespace {

using namespace rt::d3d12_xs::pso_walk;

int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        ++g_checks;                                                           \
        if (!(c)) {                                                           \
            ++g_failed;                                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);                  \
        }                                                                     \
    } while (0)

// One subobject as d3dx12 declares it: a type word, then the payload at its alignment; the entry is pointer-aligned.
template <typename T, int Type>
struct alignas(void*) Sub {
    D3D12_PIPELINE_STATE_SUBOBJECT_TYPE type = static_cast<D3D12_PIPELINE_STATE_SUBOBJECT_TYPE>(Type);
    T inner{};
};

constexpr int kRoot = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_ROOT_SIGNATURE;
constexpr int kVs = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VS;
constexpr int kPs = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PS;
constexpr int kBlend = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_BLEND;
constexpr int kMask = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_MASK;
constexpr int kRaster = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RASTERIZER;
constexpr int kDepth1 = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL1;
constexpr int kTopology = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_PRIMITIVE_TOPOLOGY;
constexpr int kTargets = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_RENDER_TARGET_FORMATS;
constexpr int kDepthFormat = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_DEPTH_STENCIL_FORMAT;
constexpr int kSample = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_SAMPLE_DESC;
constexpr int kViewInstancing = D3D12_PIPELINE_STATE_SUBOBJECT_TYPE_VIEW_INSTANCING;  // a type the walker does not model
constexpr int kConsoleAs = 23;           // the console's number for the amplification shader (24 on the PC)
constexpr int kConsoleMs = 24;           // and for the mesh shader (25 on the PC)

ID3D12RootSignature* const kProxyA = reinterpret_cast<ID3D12RootSignature*>(std::uintptr_t{0x1000});
ID3D12RootSignature* const kProxyB = reinterpret_cast<ID3D12RootSignature*>(std::uintptr_t{0x2000});
ID3D12RootSignature* const kHostA = reinterpret_cast<ID3D12RootSignature*>(std::uintptr_t{0x9a000});
ID3D12RootSignature* const kHostB = reinterpret_cast<ID3D12RootSignature*>(std::uintptr_t{0x9b000});

int g_map_calls = 0;
ID3D12RootSignature* map_proxies(ID3D12RootSignature* p) {
    ++g_map_calls;
    if (p == kProxyA) return kHostA;
    if (p == kProxyB) return kHostB;
    return p;  // a host object, or anything else, comes back as it is
}

template <typename S>
D3D12_PIPELINE_STATE_STREAM_DESC desc_of(const S& stream) {
    D3D12_PIPELINE_STATE_STREAM_DESC d{};
    d.SizeInBytes = sizeof(S);
    d.pPipelineStateSubobjectStream = const_cast<S*>(&stream);
    return d;
}

ID3D12RootSignature* root_at(const std::vector<unsigned char>& bytes, std::size_t offset) {
    ID3D12RootSignature* r = nullptr;
    std::memcpy(&r, bytes.data() + offset, sizeof(r));
    return r;
}

// What a graphics PSO stream of the title looks like: the root signature first, then shaders and fixed state.
struct GraphicsStream {
    Sub<ID3D12RootSignature*, kRoot> root;
    Sub<D3D12_SHADER_BYTECODE, kVs> vs;
    Sub<D3D12_SHADER_BYTECODE, kPs> ps;
    Sub<D3D12_BLEND_DESC, kBlend> blend;
    Sub<UINT, kMask> mask;
    Sub<D3D12_RASTERIZER_DESC, kRaster> raster;
    Sub<D3D12_DEPTH_STENCIL_DESC1, kDepth1> depth;
    Sub<D3D12_PRIMITIVE_TOPOLOGY_TYPE, kTopology> topology;
    Sub<D3D12_RT_FORMAT_ARRAY, kTargets> targets;
    Sub<DXGI_FORMAT, kDepthFormat> depth_format;
    Sub<DXGI_SAMPLE_DESC, kSample> sample;
};

// The same with the root signature after the shaders and fixed state.
struct RootLastStream {
    Sub<D3D12_SHADER_BYTECODE, kVs> vs;
    Sub<D3D12_BLEND_DESC, kBlend> blend;
    Sub<UINT, kMask> mask;
    Sub<ID3D12RootSignature*, kRoot> root;
    Sub<DXGI_SAMPLE_DESC, kSample> sample;
};

// The console's numbering: raw 23 and 24 are the amplification and mesh shaders, which the PC numbers 24 and 25; the PC reading
// finds 23 unmodelled and does not walk it.
struct ConsoleStream {
    Sub<D3D12_SHADER_BYTECODE, kPs> ps;
    Sub<D3D12_SHADER_BYTECODE, kConsoleAs> as;
    Sub<D3D12_SHADER_BYTECODE, kConsoleMs> ms;
    Sub<ID3D12RootSignature*, kRoot> root;
    Sub<DXGI_SAMPLE_DESC, kSample> sample;
};

// A type the walker does not model, with the root signature first or later.
struct UnwalkedRootFirst {
    Sub<ID3D12RootSignature*, kRoot> root;
    Sub<UINT64, kViewInstancing> view_instancing;
};
struct UnwalkedRootLater {
    Sub<UINT64, kViewInstancing> view_instancing;
    Sub<ID3D12RootSignature*, kRoot> root;
};

struct TwoRoots {
    Sub<ID3D12RootSignature*, kRoot> first;
    Sub<D3D12_SHADER_BYTECODE, kVs> vs;
    Sub<ID3D12RootSignature*, kRoot> second;
};

void test_layout_matches_the_compiler() {
    // The walker's offsets are the ones the compiler gives the d3dx12-style structs.
    GraphicsStream g;
    std::vector<Subobject> subs;
    CHECK(walk(reinterpret_cast<const unsigned char*>(&g), sizeof g, subs, false));
    CHECK(subs.size() == 11);
    const auto base = reinterpret_cast<const unsigned char*>(&g);
    auto at = [&](const void* p) { return static_cast<std::size_t>(static_cast<const unsigned char*>(p) - base); };
    if (subs.size() == 11) {
        CHECK(subs[0].type == kRoot && subs[0].payload == at(&g.root.inner) && subs[0].tag_offset == at(&g.root));
        CHECK(subs[1].type == kVs && subs[1].payload == at(&g.vs.inner));
        CHECK(subs[3].type == kBlend && subs[3].payload == at(&g.blend.inner));
        CHECK(subs[4].type == kMask && subs[4].payload == at(&g.mask.inner));
        CHECK(subs[6].type == kDepth1 && subs[6].payload == at(&g.depth.inner));
        CHECK(subs[8].type == kTargets && subs[8].payload == at(&g.targets.inner));
        CHECK(subs[10].type == kSample && subs[10].payload == at(&g.sample.inner));
    }
    // A stream cut short, or with bytes after the last entry, does not walk.
    CHECK(!walk(base, sizeof g - 4, subs, false));
    std::vector<unsigned char> longer(base, base + sizeof g);
    longer.push_back(0);
    CHECK(!walk(longer.data(), longer.size(), subs, false));
}

void test_root_signature_first() {
    GraphicsStream g;
    g.root.inner = kProxyA;
    g.mask.inner = 0xffffffffu;
    const auto d = desc_of(g);
    const std::vector<unsigned char> before(reinterpret_cast<const unsigned char*>(&g),
                                            reinterpret_cast<const unsigned char*>(&g) + sizeof g);
    std::vector<unsigned char> out;
    g_map_calls = 0;
    CHECK(patch_root_signatures(d, &map_proxies, out) == RootPatch::patched);
    CHECK(g_map_calls == 1);
    CHECK(out.size() == sizeof g);
    const std::size_t at = offsetof(GraphicsStream, root) + offsetof(decltype(g.root), inner);
    CHECK(root_at(out, at) == kHostA);
    // Everything else is the title's bytes, and the title's own stream was not written.
    std::vector<unsigned char> expected = before;
    std::memcpy(expected.data() + at, &kHostA, sizeof(kHostA));
    CHECK(out == expected);
    CHECK(std::memcmp(before.data(), &g, sizeof g) == 0);
    CHECK(g.root.inner == kProxyA);
}

void test_root_signature_later() {
    RootLastStream g;
    g.root.inner = kProxyB;
    g.mask.inner = 0xffffffffu;
    std::vector<unsigned char> out;
    CHECK(patch_root_signatures(desc_of(g), &map_proxies, out) == RootPatch::patched);
    const std::size_t at = offsetof(RootLastStream, root) + offsetof(decltype(g.root), inner);
    CHECK(out.size() == sizeof g);
    CHECK(root_at(out, at) == kHostB);
    CHECK(g.root.inner == kProxyB);
}

void test_console_numbering() {
    ConsoleStream g;
    g.root.inner = kProxyA;
    std::vector<Subobject> subs;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&g);
    CHECK(!walk(bytes, sizeof g, subs, false));  // 23 is not a PC type the walker models
    CHECK(walk(bytes, sizeof g, subs, true));
    std::vector<unsigned char> out;
    CHECK(patch_root_signatures(desc_of(g), &map_proxies, out) == RootPatch::patched);
    const std::size_t at = offsetof(ConsoleStream, root) + offsetof(decltype(g.root), inner);
    CHECK(root_at(out, at) == kHostA);  // found by the console walk, past the two entries only it can size
}

void test_unwalked_stream() {
    UnwalkedRootFirst first;
    first.root.inner = kProxyA;
    std::vector<unsigned char> out;
    CHECK(patch_root_signatures(desc_of(first), &map_proxies, out) == RootPatch::patched);  // the first subobject is mapped
    CHECK(root_at(out, offsetof(UnwalkedRootFirst, root) + offsetof(decltype(first.root), inner)) == kHostA);

    UnwalkedRootLater later;
    later.root.inner = kProxyA;
    CHECK(patch_root_signatures(desc_of(later), &map_proxies, out) == RootPatch::unwalked);  // left to the host, said so
    CHECK(out.empty());
}

void test_nothing_to_change() {
    std::vector<unsigned char> out;
    GraphicsStream g;
    g.root.inner = kHostA;  // already a host object: the map hands it back
    g_map_calls = 0;
    CHECK(patch_root_signatures(desc_of(g), &map_proxies, out) == RootPatch::unchanged);
    CHECK(g_map_calls == 1 && out.empty());

    g.root.inner = nullptr;  // no root signature: not mapped, not changed
    g_map_calls = 0;
    CHECK(patch_root_signatures(desc_of(g), &map_proxies, out) == RootPatch::unchanged);
    CHECK(g_map_calls == 0 && out.empty());

    g.root.inner = kProxyA;
    CHECK(patch_root_signatures(desc_of(g), nullptr, out) == RootPatch::unchanged);  // no map: nothing to do
    CHECK(out.empty());
}

void test_bad_input() {
    std::vector<unsigned char> out{1, 2, 3};
    D3D12_PIPELINE_STATE_STREAM_DESC none{};
    CHECK(patch_root_signatures(none, &map_proxies, out) == RootPatch::unchanged);
    CHECK(out.empty());  // an earlier result never lingers

    GraphicsStream g;
    D3D12_PIPELINE_STATE_STREAM_DESC empty = desc_of(g);
    empty.SizeInBytes = 0;
    CHECK(patch_root_signatures(empty, &map_proxies, out) == RootPatch::unchanged);

    std::vector<unsigned char> huge(kMaxStreamBytes + 8, 0);
    D3D12_PIPELINE_STATE_STREAM_DESC big{};
    big.SizeInBytes = huge.size();
    big.pPipelineStateSubobjectStream = huge.data();
    CHECK(patch_root_signatures(big, &map_proxies, out) == RootPatch::unchanged);  // refused as the stream module refuses it

    std::vector<unsigned char> tiny(8, 0);  // too short to hold a root signature entry, and not a stream
    D3D12_PIPELINE_STATE_STREAM_DESC small{};
    small.SizeInBytes = tiny.size();
    small.pPipelineStateSubobjectStream = tiny.data();
    CHECK(patch_root_signatures(small, &map_proxies, out) == RootPatch::unwalked);
    CHECK(out.empty());
}

void test_two_root_signatures() {
    TwoRoots g;
    g.first.inner = kProxyA;
    g.second.inner = kProxyB;
    std::vector<unsigned char> out;
    g_map_calls = 0;
    CHECK(patch_root_signatures(desc_of(g), &map_proxies, out) == RootPatch::patched);
    CHECK(g_map_calls == 2);
    CHECK(root_at(out, offsetof(TwoRoots, first) + offsetof(decltype(g.first), inner)) == kHostA);
    CHECK(root_at(out, offsetof(TwoRoots, second) + offsetof(decltype(g.second), inner)) == kHostB);
}

}  // namespace

int main() {
    test_layout_matches_the_compiler();
    test_root_signature_first();
    test_root_signature_later();
    test_console_numbering();
    test_unwalked_stream();
    test_nothing_to_change();
    test_bad_input();
    test_two_root_signatures();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
