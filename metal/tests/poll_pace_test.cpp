// How often a waiting thread looks for a value the GPU writes (poll_pace.h), and how late it sees one.
#include "../src/poll_pace.h"

#include <cstdio>

using leonida::PollPace;
using namespace std::chrono_literals;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("poll_pace_test:%d: %s\n", __LINE__, #x); } } while (0)

struct Wait {
    int looks = 0;
    std::chrono::nanoseconds late{};
};

// One wait for a value that comes after `comes`; a rest takes the time asked for.
static Wait wait_for(PollPace& pace, std::chrono::nanoseconds comes) {
    Wait w;
    for (std::chrono::nanoseconds t{};; t += pace.rest(t)) {
        ++w.looks;
        if (t < comes) continue;
        pace.came(t);
        w.late = t - comes;
        return w;
    }
}

int main() {
    PollPace pace(50us, 1000us);
    // Nothing known yet: often, as before.
    CHECK(wait_for(pace, 3ms).looks == 61);
    for (int i = 0; i < 8; ++i) wait_for(pace, 300ms);
    // Frames of 300 ms, not all alike: one look a millisecond until near the time, then every 50 us.
    for (const auto comes : {300ms, 310ms, 290ms, 280ms, 420ms, 300ms}) {
        const Wait w = wait_for(pace, comes);
        CHECK(w.looks < 200 + (comes - 210ms) / 50us + 20);
        CHECK(w.late <= 50us);
    }
    // One that comes far sooner is seen within a millisecond, and the next ones like it at once.
    CHECK(wait_for(pace, 20ms).late <= 1ms);
    CHECK(wait_for(pace, 20ms).late <= 50us);
    if (failures) return 1;
    std::puts("poll_pace_test: ok");
}
