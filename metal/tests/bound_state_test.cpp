// BoundState against the rule itself: an encoder that keeps what it is told, played with random draws. With the cache a draw may leave calls
// out, but what the encoder holds when it draws has to be what a draw that sets everything would have left there.
#include "../src/bound_state.h"

#include <cstdio>
#include <map>
#include <optional>
#include <random>
#include <vector>

using gta6rt::metal::BoundState;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(x, ...) \
    do { \
        ++g_checks; \
        if (!(x) && g_failed++ < 20) std::printf("FAIL %s:%d %s ", __FILE__, __LINE__, #x), std::printf(" " __VA_ARGS__), std::puts(""); \
    } while (0)

using Set = BoundState::Set;

// One buffer index of the encoder, as Metal keeps it: a buffer with an offset and maybe a stride, or bytes.
struct Held {
    const void* buffer = nullptr;
    std::uint64_t offset = 0, stride = BoundState::kNoStride;
    std::vector<std::uint8_t> bytes;
    bool operator==(const Held&) const = default;
};
struct Fake {
    std::map<std::pair<unsigned, unsigned>, Held> at;
    const void* pipeline = nullptr;
    const void* depth = nullptr;
    unsigned cull = 99, winding = 99, fill = 99, clip = 99;
    BoundState::Bias bias{9, 9, 9};
    BoundState::View view{9, 9, 9, 9, 9, 9};
    BoundState::Box box{9, 9, 9, 9};
    BoundState::Colour blend{9, 9, 9, 9};
    BoundState::Refs refs{9, 9};
    bool wrong = false;  // Metal would refuse the call
    std::uint64_t calls = 0;

    void buffer(unsigned stage, unsigned index, const void* b, std::uint64_t offset, std::uint64_t stride) {
        ++calls;
        at[{stage, index}] = {b, offset, stride, {}};
    }
    void offset(unsigned stage, unsigned index, std::uint64_t to, std::uint64_t stride) {
        ++calls;
        Held& h = at[{stage, index}];
        // setVertexBufferOffset wants a buffer there, bound the same way (with or without a stride of its own).
        if (!h.buffer || (h.stride == BoundState::kNoStride) != (stride == BoundState::kNoStride)) wrong = true;
        h.offset = to;
        h.stride = stride;
    }
    void bytes(unsigned stage, unsigned index, const std::vector<std::uint8_t>& data) {
        ++calls;
        at[{stage, index}] = {nullptr, 0, BoundState::kNoStride, data};
    }
};

void put(BoundState& s, Fake& e, BoundState::Stage stage, unsigned index, const void* b, std::uint64_t offset,
         std::uint64_t stride = BoundState::kNoStride) {
    switch (s.buffer(stage, index, b, offset, stride)) {
    case Set::nothing: break;
    case Set::offset: e.offset(stage, index, offset, stride); break;
    case Set::all: e.buffer(stage, index, b, offset, stride); break;
    }
}
void put(BoundState& s, Fake& e, BoundState::Stage stage, unsigned index, const std::vector<std::uint8_t>& data) {
    if (s.bytes(stage, index, data.data(), data.size())) e.bytes(stage, index, data);
}

void simple() {
    BoundState s;
    int a = 0, b = 0;
    CHECK(s.pipeline(&a));
    CHECK(!s.pipeline(&a));
    CHECK(s.pipeline(&b));
    CHECK(s.pipeline(&a));
    CHECK(s.cull(0) && !s.cull(0) && s.cull(2) && !s.cull(2));
    CHECK(s.viewport({0, 0, 640, 360, 0, 1}) && !s.viewport({0, 0, 640, 360, 0, 1}) && s.viewport({0, 0, 640, 360, 0, 0.5}));
    CHECK(s.stencil({1, 1}) && !s.stencil({1, 1}) && s.stencil({1, 2}));
    CHECK(s.buffer(BoundState::vertex, 3, &a, 0) == Set::all);
    CHECK(s.buffer(BoundState::vertex, 3, &a, 0) == Set::nothing);
    CHECK(s.buffer(BoundState::vertex, 3, &a, 16) == Set::offset);
    CHECK(s.buffer(BoundState::vertex, 3, &b, 16) == Set::all);
    CHECK(s.buffer(BoundState::fragment, 3, &b, 16) == Set::all, "each stage has its own");
    CHECK(s.buffer(BoundState::vertex, 4, &b, 16) == Set::all, "each index is its own");
    CHECK(s.buffer(BoundState::vertex, 3, &b, 16, 32) == Set::all, "with a stride after without one");
    CHECK(s.buffer(BoundState::vertex, 3, &b, 16, 32) == Set::nothing);
    CHECK(s.buffer(BoundState::vertex, 3, &b, 16, 24) == Set::offset, "another stride");
    CHECK(s.buffer(BoundState::vertex, 3, &b, 16) == Set::all, "without a stride after one");
    CHECK(s.buffer(BoundState::vertex, 5, nullptr, 0) == Set::all && s.buffer(BoundState::vertex, 5, nullptr, 0) == Set::all, "no buffer: always");
    CHECK(s.buffer(BoundState::vertex, 31, &a, 0) == Set::all && s.buffer(BoundState::vertex, 31, &a, 0) == Set::all, "an index past the last");
    s.forget();
    CHECK(s.pipeline(&a) && s.cull(2) && s.buffer(BoundState::vertex, 3, &b, 16) == Set::all, "a new encoder");

    std::vector<std::uint8_t> p(144, 1), q(144, 2), big(300, 3);
    CHECK(s.bytes(BoundState::vertex, 7, p.data(), p.size()) && !s.bytes(BoundState::vertex, 7, p.data(), p.size()));
    CHECK(!s.bytes(BoundState::vertex, 7, p.data(), p.size()) && s.bytes(BoundState::vertex, 7, p.data(), 100), "a shorter one is another one");
    CHECK(s.bytes(BoundState::vertex, 7, q.data(), q.size()));
    CHECK(s.bytes(BoundState::vertex, 8, p.data(), 16) && !s.bytes(BoundState::vertex, 7, q.data(), q.size()), "two indices of a stage");
    CHECK(!s.bytes(BoundState::vertex, 8, p.data(), 16));
    CHECK(s.bytes(BoundState::vertex, 9, p.data(), 16), "a third takes the place of the one not used for longest");
    CHECK(!s.bytes(BoundState::vertex, 8, p.data(), 16) && s.bytes(BoundState::vertex, 7, q.data(), q.size()));
    CHECK(s.bytes(BoundState::vertex, 7, big.data(), big.size()) && s.bytes(BoundState::vertex, 7, big.data(), big.size()), "too long to keep");
    CHECK(s.bytes(BoundState::vertex, 7, q.data(), q.size()) && !s.bytes(BoundState::vertex, 7, q.data(), q.size()));
    CHECK(s.buffer(BoundState::vertex, 7, &a, 0) == Set::all && s.bytes(BoundState::vertex, 7, q.data(), q.size()), "a buffer where bytes were");
    CHECK(s.buffer(BoundState::vertex, 7, &a, 0) == Set::all, "bytes where a buffer was");
    s.lost(BoundState::vertex, 7);
    CHECK(s.buffer(BoundState::vertex, 7, &a, 0) == Set::all, "someone else set it");
    CHECK(s.bytes(BoundState::fragment, 7, q.data(), q.size()));
    s.lost(BoundState::fragment, 7);
    CHECK(s.bytes(BoundState::fragment, 7, q.data(), q.size()));

    BoundState off(false);
    CHECK(off.pipeline(&a) && off.pipeline(&a) && off.buffer(BoundState::vertex, 0, &a, 0) == Set::all &&
          off.buffer(BoundState::vertex, 0, &a, 0) == Set::all && off.buffer(BoundState::vertex, 0, &a, 8) == Set::all);
    CHECK(off.bytes(BoundState::vertex, 0, p.data(), p.size()) && off.bytes(BoundState::vertex, 0, p.data(), p.size()));
}

void play(unsigned seed, bool on, std::uint64_t& calls) {
    std::mt19937 rng(seed);
    const auto of = [&](unsigned n) { return unsigned(rng() % n); };
    int buffers[4]{}, pipelines[3]{}, depths[2]{};
    BoundState s(on);
    Fake e;
    for (int draw = 0; draw < 400; ++draw) {
        if (!of(25)) {
            calls += e.calls;
            e = {};
            s.forget();
        }
        if (!of(20)) {  // a kernel or a wrapper of the backend's own, past the cache
            const auto stage = BoundState::Stage(of(BoundState::stages));
            const unsigned index = of(6);
            e.buffer(stage, index, &buffers[of(4)], of(3) * 16, BoundState::kNoStride);
            s.lost(stage, index);
        }
        Fake want;
        want.pipeline = &pipelines[of(3)];
        want.depth = &depths[of(2)];
        want.cull = of(3), want.winding = of(2), want.fill = of(2), want.clip = of(2);
        want.bias = {float(of(2)), 0, float(of(2))};
        want.view = {0, 0, 640.0 / (1 + of(2)), 360, 0, 1};
        want.box = {0, 0, 640u / (1 + of(2)), 360};
        want.blend = {1, 1, 1, float(of(2))};
        want.refs = {of(2), of(2)};
        if (s.pipeline(want.pipeline)) e.pipeline = want.pipeline, ++e.calls;
        if (s.depth_state(want.depth)) e.depth = want.depth, ++e.calls;
        if (s.cull(want.cull)) e.cull = want.cull, ++e.calls;
        if (s.winding(want.winding)) e.winding = want.winding, ++e.calls;
        if (s.fill(want.fill)) e.fill = want.fill, ++e.calls;
        if (s.clip(want.clip)) e.clip = want.clip, ++e.calls;
        if (s.bias(want.bias)) e.bias = want.bias, ++e.calls;
        if (s.viewport(want.view)) e.view = want.view, ++e.calls;
        if (s.scissor(want.box)) e.box = want.box, ++e.calls;
        if (s.blend(want.blend)) e.blend = want.blend, ++e.calls;
        if (s.stencil(want.refs)) e.refs = want.refs, ++e.calls;
        for (unsigned stage = 0; stage < BoundState::stages; ++stage) {
            for (unsigned index = 0; index < 6; ++index) {
                if (of(4) == 0) continue;  // this draw does not use it
                const auto st = BoundState::Stage(stage);
                if (of(4) == 0) {
                    const std::vector<std::uint8_t> data(of(10) ? 16 + 16 * of(2) : 272, std::uint8_t(of(2)));
                    put(s, e, st, index, data);
                    want.at[{stage, index}] = {nullptr, 0, BoundState::kNoStride, data};
                } else {
                    const void* b = &buffers[of(4)];
                    const std::uint64_t offset = of(3) * 16, stride = of(2) ? BoundState::kNoStride : 12 + 4 * of(2);
                    put(s, e, st, index, b, offset, stride);
                    want.at[{stage, index}] = {b, offset, stride, {}};
                }
            }
        }
        CHECK(!e.wrong, "seed %u draw %d: an offset without its buffer", seed, draw);
        CHECK(e.pipeline == want.pipeline && e.depth == want.depth && e.cull == want.cull && e.winding == want.winding && e.fill == want.fill &&
                  e.clip == want.clip && e.bias == want.bias && e.view == want.view && e.box == want.box && e.blend == want.blend && e.refs == want.refs,
              "seed %u draw %d", seed, draw);
        for (const auto& [key, held] : want.at)
            CHECK(e.at[key] == held, "seed %u draw %d stage %u index %u", seed, draw, key.first, key.second);
    }
    calls += e.calls;
}
}  // namespace

int main() {
    simple();
    std::uint64_t with = 0, without = 0;
    for (unsigned seed = 1; seed <= 60; ++seed) {
        play(seed, true, with);
        play(seed, false, without);
    }
    CHECK(with < without, "%llu calls with, %llu without", (unsigned long long)with, (unsigned long long)without);
    std::printf("bound state: %d checks, %d failed; %llu calls with, %llu without\n", g_checks, g_failed, (unsigned long long)with,
                (unsigned long long)without);
    return g_failed ? 1 : 0;
}
