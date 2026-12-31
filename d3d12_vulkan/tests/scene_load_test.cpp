// When the title's scene is drawn lighter (scene_load.h), with a made-up title: places that need differing times, of which each step takes a part away.
#include "../src/scene_load.h"

#include <cstdio>
#include <functional>

using leonida::SceneLoad;

namespace {

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what, double got) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    std::printf("FAIL: %s (got %g)\n", what, got);
}

struct Run {
    int changes = 0, step = 0;
    double mean_ms = 0;  // a frame
};

// `need`: ms at second t with nothing taken away. A frame never comes sooner than `turn` ms after the last.
Run play(SceneLoad& load, double seconds, double turn, double each_step, const std::function<double(double)>& need) {
    Run out;
    double t = 0;
    int frames = 0;
    unsigned noise = 3;
    for (; t < seconds; ++frames) {
        noise = noise * 1664525u + 1013904223u;
        const double takes = need(t) * (1 - each_step * load.step()) * (0.92 + 0.16 * double(noise >> 8) / (1u << 24)), interval = takes > turn ? takes : turn;
        t += interval / 1000;
        if (load.frame(std::uint64_t(interval * 1000), std::uint64_t((interval - takes) * 1000))) ++out.changes;
    }
    out.step = load.step();
    out.mean_ms = 1000 * t / frames;
    return out;
}

}  // namespace

int main() {
    {
        SceneLoad load;
        const Run r = play(load, 120, 33.3, 0.1, [](double) { return 20.0; });
        check(r.step == 0 && r.changes == 0, "a light scene stays as chosen", r.step);
    }
    {
        SceneLoad load;
        play(load, 4, 33.3, 0.12, [](double) { return 300.0; });
        check(load.step() == SceneLoad::kSteps, "3 frames a second: everything at once", load.step());
        const Run r = play(load, 600, 33.3, 0.12, [](double) { return 300.0; });
        check(r.changes == 0, "and it stays there", r.changes);
        check(r.mean_ms < 200, "the frames are shorter", r.mean_ms);
    }
    {
        SceneLoad load;
        const Run r = play(load, 30, 33.3, 0.12, [](double) { return 40.0; });
        check(r.step > 0 && r.step < SceneLoad::kSteps, "a little too heavy: only as light as it takes", r.step);
    }
    {
        SceneLoad load;
        play(load, 20, 33.3, 0.12, [](double) { return 300.0; });
        const Run r = play(load, 60, 33.3, 0.12, [](double) { return 12.0; });
        check(r.step == 0 && r.changes == SceneLoad::kSteps, "in a room the detail comes back", r.step);
    }
    {
        // As light as possible it needs 20 ms, a step heavier 40: each try costs a few frames, and they become rare.
        SceneLoad load;
        play(load, 20, 33.3, 0, [](double) { return 100.0; });
        const auto need = [&](double) { return load.step() == SceneLoad::kSteps ? 20.0 : 40.0; };
        const Run first = play(load, 120, 33.3, 0, need), later = play(load, 600, 33.3, 0, need);
        check(first.changes >= 2 && first.changes <= 10, "tries at first", first.changes);
        check(later.changes <= 10, "few in ten minutes", later.changes);
    }
    {
        SceneLoad load;
        for (int i = 0; i < 40; ++i) load.frame(5'000'000, 0);
        check(load.step() == 0, "a pause says nothing", load.step());
    }
    std::printf("scene_load_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
