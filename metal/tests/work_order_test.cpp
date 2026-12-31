// WorkOrder against the rule itself: a list of encoders and barriers made at random, and for every pair of them whether a chain of barriers
// puts the later one after the earlier one. The fences are played as Metal does: a wait is for the last signal before it.
#include "../src/work_order.h"

#include <algorithm>
#include <cstdio>
#include <random>
#include <vector>

using leonida::WorkOrder;

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(x, ...) \
    do { \
        ++g_checks; \
        if (!(x) && g_failed++ < 20) std::printf("FAIL %s:%d %s ", __FILE__, __LINE__, #x), std::printf(" " __VA_ARGS__), std::puts(""); \
    } while (0)

struct Node {
    std::uint32_t stage;
    std::vector<int> targets;
    std::vector<bool> after;  // of the nodes before it, those it starts after
};
struct Barrier {
    std::size_t at;  // before this node
    std::uint32_t before, after;
    bool reads = false;  // from reading to reading
};

struct Play {
    WorkOrder order;
    std::vector<Node> nodes;
    std::vector<Barrier> barriers;
    std::array<int, WorkOrder::kSlots> signalled{};
    int fake[8]{};
    std::size_t waits = 0, encoders = 0, most = 0;

    Play() { signalled.fill(-1); }

    void wait(Node& n, WorkOrder::Slots slots) {
        waits += std::popcount(slots);
        most = std::max<std::size_t>(most, std::popcount(slots));
        for (; slots; slots &= slots - 1) {
            const int from = signalled[std::countr_zero(slots)];
            CHECK(from >= 0, "a wait for a fence nobody signals");
            if (from < 0) continue;
            n.after[from] = true;
            for (int i = 0; i < from; ++i) n.after[i] = n.after[i] || nodes[from].after[i];
        }
    }
    WorkOrder::Work render(std::vector<int> targets, bool everything = false) {
        std::vector<const void*> t;
        for (int i : targets) t.push_back(&fake[i]);
        const WorkOrder::Work w = order.render(t, everything);
        Node v{WorkOrder::vertices, {}, std::vector<bool>(nodes.size())};
        wait(v, w.wait);
        nodes.push_back(v);
        Node p{WorkOrder::pixels, targets, v.after};
        p.after.push_back(true);  // its own vertices
        wait(p, w.wait_pixels);
        nodes.push_back(p);
        CHECK(w.slot != w.vertices, "one fence for two stages");
        signalled[w.vertices] = int(nodes.size()) - 2;
        signalled[w.slot] = int(nodes.size()) - 1;
        ++encoders;
        return w;
    }
    WorkOrder::Work other(bool everything = false) {
        const WorkOrder::Work w = order.other(everything);
        Node n{WorkOrder::compute, {}, std::vector<bool>(nodes.size())};
        wait(n, w.wait);
        nodes.push_back(n);
        signalled[w.slot] = int(nodes.size()) - 1;
        ++encoders;
        return w;
    }
    void barrier(std::uint32_t before, std::uint32_t after) {
        barriers.push_back({nodes.size(), before, after});
        order.barrier(before, after);
    }
    void hand_on(std::uint32_t before, std::uint32_t after) {
        barriers.push_back({nodes.size(), before, after, true});
        order.hand_on(before, after);
    }
    // Whether the rule puts node y after node x.
    bool needed(std::size_t x, std::size_t y) const {
        for (int t : nodes[x].targets)
            for (int u : nodes[y].targets)
                if (t == u) return true;
        std::uint32_t reached = 0;  // the stages that later work starts after x in
        for (const Barrier& b : barriers) {
            if (b.at <= x || b.at > y) continue;
            if (b.before & (b.reads ? reached : reached | nodes[x].stage)) reached |= b.after;
        }
        return reached & nodes[y].stage;
    }
    double compare() {
        std::size_t ordered = 0, pairs = 0;
        for (std::size_t y = 0; y < nodes.size(); ++y)
            for (std::size_t x = 0; x < y; ++x) {
                ++pairs;
                ordered += nodes[y].after[x];
                if (needed(x, y)) CHECK(nodes[y].after[x], "node %zu (stage %u) runs beside node %zu (stage %u)", y, nodes[y].stage, x, nodes[x].stage);
            }
        return pairs ? double(ordered) / double(pairs) : 0;
    }
};

void by_hand() {
    {  // the vertices of a pass that reads what the pass before drew run beside that one's pixels
        Play p;
        p.render({0});
        p.barrier(WorkOrder::pixels, WorkOrder::pixels);
        p.render({1});
        CHECK(!p.nodes[2].after[1] && !p.nodes[2].after[0] && p.nodes[3].after[1]);
        p.compare();
    }
    {  // compute that only waits for pixels leaves later vertices alone
        Play p;
        p.render({0});
        p.barrier(WorkOrder::pixels, WorkOrder::compute);
        p.other();
        p.render({1});
        CHECK(p.nodes[2].after[1] && !p.nodes[3].after[2] && !p.nodes[4].after[2]);
        p.compare();
    }
    {  // more work in an open encoder
        Play p;
        const auto c = p.other();
        CHECK(p.order.stays(c.slot) && !p.order.waits_for(c.slot));
        p.barrier(WorkOrder::vertices, WorkOrder::pixels);
        CHECK(p.order.stays(c.slot) && !p.order.waits_for(c.slot));
        p.barrier(WorkOrder::compute, WorkOrder::compute);
        CHECK(p.order.stays(c.slot) && p.order.waits_for(c.slot));
        p.render({0});
        CHECK(!p.nodes[1].after[0]);
        p.barrier(WorkOrder::pixels, WorkOrder::compute);
        CHECK(!p.order.stays(c.slot));
        p.compare();
    }
    {  // what compute wrote for the pixels is read by vertices after a barrier that is only about reading
        Play p;
        p.other();
        p.barrier(WorkOrder::compute, WorkOrder::pixels);
        const auto r = p.render({0});
        CHECK(!p.nodes[1].after[0] && p.nodes[2].after[0] && p.order.stays_render(r));
        p.hand_on(WorkOrder::pixels, WorkOrder::vertices);
        CHECK(!p.order.stays_render(r));
        p.render({1});
        CHECK(p.nodes[3].after[0] && !p.nodes[3].after[2]);
        p.compare();
    }
}

void at_random(unsigned seed, bool only_full) {
    std::mt19937 rng(seed);
    const auto below = [&](unsigned n) { return unsigned(rng() % n); };
    Play p;
    const unsigned barriers = 1 + below(12);  // of 16 steps
    for (int i = 0; i < 260; ++i) {
        if (below(16) < barriers) {
            if (!only_full && below(5) == 0) {
                p.hand_on(1 + below(7), 1 + below(7));
                continue;
            }
            if (only_full || below(24) == 0) p.barrier(WorkOrder::every, WorkOrder::every);
            else p.barrier(1u << below(3) | (below(3) ? 0 : 1u << below(3)), below(12) ? 1u << below(3) | (below(3) ? 0 : 1u << below(3)) : 0);
            continue;
        }
        const bool everything = below(40) == 0;
        if (below(3)) {
            std::vector<int> targets;
            for (unsigned n = below(4); n; --n)
                if (const int t = int(below(8)); std::find(targets.begin(), targets.end(), t) == targets.end()) targets.push_back(t);
            const std::size_t before = p.nodes.size();
            p.render(targets, everything);
            if (everything)
                for (std::size_t x = 0; x < before; ++x) CHECK(p.nodes[before].after[x], "everything: %zu", x);
        } else {
            const std::size_t before = p.nodes.size();
            p.other(everything);
            if (everything)
                for (std::size_t x = 0; x < before; ++x) CHECK(p.nodes[before].after[x], "everything: %zu", x);
        }
    }
    p.compare();
    CHECK(p.encoders == 0 || double(p.waits) / double(p.encoders) < 16, "%zu waits for %zu encoders", p.waits, p.encoders);
}

// A frame as a console title makes one: no order that the barriers do not ask for.
void frame() {
    Play p;
    for (int pass = 0; pass < 6; ++pass) {
        p.render({pass});
        p.barrier(WorkOrder::pixels, WorkOrder::pixels);
    }
    for (std::size_t v = 2; v < p.nodes.size(); v += 2)
        for (std::size_t x = 0; x < v; ++x) CHECK(!p.nodes[v].after[x], "vertices of pass %zu wait", v / 2);
    p.barrier(WorkOrder::pixels, WorkOrder::compute);
    p.other();
    for (std::size_t x = 1; x < 12; x += 2) CHECK(p.nodes[12].after[x], "pass %zu", x / 2);
    p.compare();
}
}  // namespace

int main() {
    by_hand();
    frame();
    for (unsigned seed = 0; seed < 600; ++seed) at_random(seed, seed % 8 == 7);
    std::printf("work_order_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed != 0;
}
