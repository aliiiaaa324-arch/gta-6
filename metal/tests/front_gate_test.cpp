// Host test of src/front_gate.h.
#include "../src/front_gate.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

using namespace gta6rt::metal;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    FrontGate gate;
    std::atomic<bool> background{false}, stop{false};
    std::atomic<int> committed{0}, in_background{0};
    std::vector<std::thread> queues;
    for (int i = 0; i < 6; ++i)
        queues.emplace_back([&] {
            while (!stop.load()) {
                FrontGate::Pass pass(gate);
                if (background.load()) ++in_background;
                ++committed;
                std::this_thread::yield();
                if (background.load()) ++in_background;
            }
        });
    const auto more = [&] {  // another commit gets through
        const int from = committed.load();
        for (int i = 0; i < 20000 && committed.load() <= from + 6; ++i) std::this_thread::sleep_for(std::chrono::microseconds(500));
        return committed.load() > from + 6;
    };
    for (int round = 0; round < 50; ++round) {
        CHECK(more());
        gate.leave();
        background = true;
        CHECK(gate.away());
        const int then = committed.load();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        CHECK(committed.load() == then);
        background = false;
        gate.come_back();
        gate.come_back();  // said twice: counted once
        CHECK(gate.returns() == std::uint64_t(round) + 1 && !gate.away());
    }
    // Home and the background at once: shut until both are over, and the time away counts once.
    using namespace std::chrono_literals;
    const auto away = gate.time_away();
    gate.leave(FrontGate::Why::Home);
    std::this_thread::sleep_for(20ms);
    gate.leave();
    gate.come_back();
    CHECK(gate.away() && gate.returns() == 50);
    CHECK(gate.time_away() - away >= 20ms);
    gate.come_back(FrontGate::Why::Home);
    CHECK(!gate.away() && gate.returns() == 51);
    const auto stands = gate.time_away();
    std::this_thread::sleep_for(5ms);
    CHECK(gate.time_away() == stands);
    CHECK(more());
    stop = true;
    for (auto& t : queues) t.join();
    CHECK(in_background.load() == 0);
    std::printf("front_gate_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
