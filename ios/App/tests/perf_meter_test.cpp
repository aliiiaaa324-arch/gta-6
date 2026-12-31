// Host test of PerfMeter.{h,cpp}.
#include "../PerfMeter.h"

#include <cmath>
#include <cstdio>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool near(double a, double b, double by = 0.01) { return std::fabs(a - b) <= by; }

int main() {
    PerfMeter empty;
    CHECK(empty.numbers().fps == 0 && empty.numbers().gpu < 0 && empty.numbers().graph.empty());

    PerfMeter m;
    PerfReading r;
    r.cores = 6, r.thread = 0.94;
    for (int half = 0; half <= 120; ++half) {  // a minute at 30, read twice a second, with one long frame
        r.at = 100 + half * 0.5;
        r.frames.assign(half ? 15 : 0, 1000 / 30.f);
        if (half == 60) r.frames[3] = 881.8f;
        m.add(r);
        r.gpu_ns += 220'000'000, r.cpu_s += 1.14, r.phone_busy += 204, r.phone_all += 300;
    }
    PerfNumbers n = m.numbers();
    CHECK(near(n.fps, 30) && near(n.ms, 33.33) && n.graph.size() == PerfMeter::kGraph && near(n.longest_ms, 881.8, 0.1));
    CHECK(near(n.gpu, 0.44) && near(n.cpu, 0.38) && near(n.phone, 0.68) && near(n.thread, 0.94));
    CHECK(near(n.low01, 1000 / 881.8, 0.01) && near(n.low1, 18000 / (881.8 + 17 * 1000 / 30.), 0.05));

    r.frames.clear(), r.at += 0.5, m.add(r);
    CHECK(near(m.numbers().fps, 30));  // between two frames
    r.at += 5, m.add(r);
    CHECK(m.numbers().fps == 0 && m.numbers().longest_ms > 800);  // it stands still
    r.at += 60, m.add(r);
    CHECK(m.numbers().longest_ms == 0 && m.numbers().graph.empty());
    r.frames = {250, 250, 0}, r.at += 0.5, r.thread = 1.4, m.add(r);
    CHECK(near(m.numbers().fps, 4) && m.numbers().thread == 1);

    PerfMeter two;
    r = {};
    for (int half = 0; half < 10; ++half) {  // ten a second, and one made before each
        r.at = 10 + half * 0.5, r.frames.assign(5, 100), r.made += 5;
        two.add(r);
    }
    CHECK(near(two.numbers().fps, 10) && near(two.numbers().shown_fps, 20));
    for (int half = 0; half < 3; ++half) r.at += 0.5, two.add(r);
    CHECK(near(two.numbers().fps, 10) && two.numbers().shown_fps == 0);

    CHECK(between_words(false, 1) == "Off" && between_words(true, 1) == "MetalFX" && between_words(true, 2) == "Light");
    CHECK(between_words(true, 0) == "Waiting" && between_words(true, 3) == "Paused: slow" && between_words(true, 4) == "Paused: hot");
    CHECK(two.numbers().to_screen_ms == 0);
    PerfMeter late;  // each picture 90 ms from its beginning to the screen
    r = {};
    for (int half = 0; half < 5; ++half) {
        r.at = 10 + half * 0.5, r.frames.assign(5, 100), r.screen_samples += 5, r.screen_ns += 5 * 90'000'000ull, r.between = 3;
        late.add(r);
    }
    CHECK(near(late.numbers().to_screen_ms, 90) && late.numbers().between == 3);

    CHECK(limit_words("30", false).first == "Capped at 30 FPS" && limit_words("max", true) == std::make_pair(std::string("No limit"), std::string("FPS Boost is on")));
    CHECK(limit_words("steady", false).first == "Steady");
    CHECK(with_commas(0) == "0" && with_commas(999) == "999" && with_commas(23260) == "23,260" && with_commas(1234567) == "1,234,567");
    std::printf("perf_meter_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
