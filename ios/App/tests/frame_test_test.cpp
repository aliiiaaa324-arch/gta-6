// Host test of FrameTest.{h,cpp}.
#include "../FrameTest.h"

#include <cmath>
#include <cstdio>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static bool near(double a, double b, double by = 0.01) { return std::fabs(a - b) <= by; }

int main() {
    FrameTest t;
    FrameTest::Reading r;
    r.of.cores = 6, r.of.thread = 0.9, r.of.at = 50;
    r.of.frames = {9999};  // what was in the list before the test
    t.add(r);
    CHECK(t.left() == 35 && !t.done() && t.result().frames == 0 && t.result().gpu < 0);

    // Five seconds of slow frames while the pipelines are made: none of it counts.
    const auto half = [&](int frames, float ms) {
        r.of.at += 0.5;
        r.of.frames.assign(static_cast<std::size_t>(frames), ms);
        r.of.gpu_ns += 200'000'000, r.of.cpu_s += 1.5, r.draws += static_cast<std::uint64_t>(frames) * 4612, r.memory = 900'000'000;
        t.add(r);
    };
    r.of.thread = 0.2;
    for (int i = 0; i < 10; ++i) half(5, 100);
    CHECK(near(t.left(), 30) && t.result().frames == 0);

    r.of.thread = 0.9;
    for (int i = 0; i < 30; ++i) half(40, 12.5);
    CHECK(near(t.left(), 15) && near(t.result().fps, 80) && near(t.result().low1, 80));

    // Away for 20 seconds: the long frame, and all that was counted meanwhile, is left out.
    r.of.at += 20, r.of.frames = {20000}, r.of.gpu_ns += 9'000'000'000, r.draws += 77777, r.away = true;
    t.add(r);
    r.away = false;
    CHECK(near(t.left(), 15) && t.result().longest_ms == 12.5);
    for (int i = 0; i < 30; ++i) half(40, i == 9 ? 25.f : 12.5f);
    CHECK(t.done() && t.left() == 0);
    const FrameTestResult got = t.result();
    CHECK(got.frames == 2400 && near(got.seconds, 30.5) && near(got.fps, 2400 / 30.5) && near(got.low1, 40) && got.longest_ms == 25);
    CHECK(near(got.gpu, 0.4) && near(got.cpu, 0.5) && near(got.thread, 0.9) && near(got.draws, 4612, 0.5) && got.memory == 900'000'000);
    CHECK(line_of(got) == "79 FPS, slowest 1% 40 FPS, longest frame 25 ms");

    const auto rows = rows_of(got);
    CHECK(rows.size() == 7 && rows[2].second == "4,612" && rows[3].second == "40%" && rows[5].second == "One processor thread" && rows[6].second == "900 MB");
    FrameTestResult other = got;
    other.memory = 2'640'000'000;
    CHECK(rows_of(other)[6].second == "2.6 GB");
    other.gpu = 0.97;
    CHECK(limit_of(other) == "The graphics chip");
    other.fps = 119.8;
    CHECK(limit_of(other) == "The display");
    other = {};
    other.fps = 4.62, other.low1 = 3.1, other.longest_ms = 401.4;
    CHECK(line_of(other) == "4.6 FPS, slowest 1% 3.1 FPS, longest frame 401 ms" && rows_of(other)[3].second == "–" && rows_of(other)[2].second == "–");
    CHECK(limit_of(other) == "Waits in between");
    std::printf("frame_test_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
