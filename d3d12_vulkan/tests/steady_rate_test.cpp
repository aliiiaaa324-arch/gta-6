// The steady frame rate (steady_rate.h) by itself, and with the frame pacer around a made-up title and a model of the display. Everything
// runs on a clock that only the test moves. What this proves: which rate is chosen for a load, that it is held, and that frames then stay
// on the display equally long. What it does not: the load of the real title, or the display of a phone.
#include "frame_pacer.h"
#include "steady_rate.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

using namespace leonida;

namespace {

int g_checks = 0, g_failed = 0;

void check(bool ok, const char* what, double got = 0) {
    ++g_checks;
    if (ok) return;
    ++g_failed;
    std::printf("FAIL: %s (got %g)\n", what, got);
}

struct Noise {  // the same numbers on every machine
    std::uint32_t state = 7;
    double next() { state = state * 1664525u + 1013904223u; return double(state >> 8) / double(1u << 24); }  // 0 to 1
    double around(double middle, double by) { return middle + by * (next() + next() + next() - 1.5) * 2; }
};

// `seconds` of frames that each need `need_us`, and keep their turns when they can.
int feed(SteadyRate& s, double seconds, double need_us) {
    int changes = 0;
    for (double t = 0; t < seconds * 1e6;) {
        const double interval = std::max(need_us, double(s.period_us()));
        changes += s.frame(std::uint64_t(interval), std::uint64_t(interval - need_us));
        t += interval;
    }
    return changes;
}

void rates() {
    SteadyRate s(120);
    check(s.refreshes() == 4 && s.period_us() == 33333, "120 Hz: starts at 30 a second", s.rate());
    s.set_refresh(60);
    check(s.refreshes() == 2 && s.period_us() == 33333, "60 Hz: the same 30 a second", s.rate());
    s.set_refresh(0);
    check(s.refresh_hz() == 60, "a display that says nothing counts as 60 Hz", s.refresh_hz());
    s.set_refresh(120);
    feed(s, 60, 5000);
    check(s.refreshes() == 2, "with little to do it climbs to 60 a second and no further", s.rate());
    s.set_refresh(60);
    check(s.refreshes() == 1, "60 a second stay 60 when the display slows down (Low Power Mode)", s.rate());
    s.set_refresh(48);
    check(s.refreshes() == 1 && s.period_us() == 20833, "48 Hz: a frame on every refresh", s.rate());
}

void falls_and_climbs() {
    SteadyRate s(120);
    check(feed(s, 3, 20000) == 0, "nothing changes in the first seconds", s.rate());
    feed(s, 20, 20000);
    check(s.refreshes() == 3, "frames of 20 ms: 40 a second", s.rate());
    check(feed(s, 1, 38000) == 1 && s.refreshes() == 5, "frames of 38 ms: at once 24 a second, in one step", s.rate());
    check(feed(s, 1, 38000) == 0, "which is held", s.rate());
    feed(s, 3, 90000);
    check(s.refreshes() == 8, "frames of 90 ms: 15 a second is the least", s.rate());
    check(feed(s, 60, 90000) == 0, "and no higher rate is tried", s.rate());
    feed(s, 60, 12000);
    check(s.refreshes() == 2, "frames of 12 ms: back at 60 a second", s.rate());
}

void one_long_frame() {
    SteadyRate s(120);
    feed(s, 20, 20000);
    int changes = 0;
    for (int i = 0; i < 20; ++i) {
        changes += s.frame(400000, 0);  // a shader is being made
        changes += feed(s, 2, 20000);
    }
    check(changes == 0 && s.refreshes() == 3, "a frame of 400 ms every two seconds: the rate stays", s.rate());
}

// A title that keeps two frames in flight, asks for its own 33,333 us and waits for the flip before each present, as the real one does;
// the pacer; and a display on which a frame begins at a refresh and stays for what was asked at least.
struct Shown {
    double rate = 0, even = 0;  // frames a second at the end; the share of frames shown as long as the one before
    int changes = 0;
};
Shown play(double hz, double seconds, const std::function<void(double t, double& cpu_ms, double& gpu_ms)>& load, bool steady = true) {
    ManualFrameClock clock;
    FramePacer pacer(clock);
    SteadyRate rate(hz);
    pacer.set_frame_interval(33333, 1, 0);
    pacer.schedule_frame_event(frame_event_origin, 0, 0);
    if (steady) pacer.set_chosen_period_us(rate.period_us());
    else pacer.set_uncapped(true);
    const auto now = [&] { return double(clock.now_us()) / 1000; };
    const auto until = [&](double ms) { if (ms > now()) clock.advance_us(std::uint64_t((ms - now()) * 1000 + 0.5)); };
    const double refresh = 1000 / hz;
    std::vector<double> done, shown;
    double last = 0;
    std::size_t even = 0;
    Shown out;
    while (now() < seconds * 1000) {
        const std::size_t k = done.size();
        double cpu = 0, gpu = 0;
        load(now() / 1000, cpu, gpu);
        if (k >= 2) until(done[k - 2]);
        until(now() + cpu);
        done.push_back((k ? std::max(done[k - 1], now()) : now()) + gpu);
        const double asked = now();
        while (pacer.wait_frame_event(frame_event_flip, 0, 0, nullptr) != pacer_hr::ok) clock.advance_us(100);
        if (k >= 3) until(shown[k - 2]);  // three pictures of the display's
        const double waited = now() - asked;
        double at = std::max(now(), done[k]);
        if (k) at = std::max(at, shown[k - 1] + (steady ? rate.refreshes() - 0.25 : 0.5) * refresh);
        shown.push_back(std::ceil(at / refresh - 1e-6) * refresh);
        if (k >= 2) even += std::fabs((shown[k] - shown[k - 1]) - (shown[k - 1] - shown[k - 2])) < refresh / 2;
        pacer.commit_present_token(0, 1);
        if (k && steady && rate.frame(std::uint64_t((now() - last) * 1000), std::uint64_t(waited * 1000))) {
            ++out.changes;
            pacer.set_chosen_period_us(rate.period_us());
        }
        last = now();
    }
    out.rate = rate.rate();
    out.even = double(even) / double(shown.size() - 2);
    return out;
}

void whole_way() {
    Noise n;
    const auto cpu = [&](double middle, double by) { return [&n, middle, by](double, double& c, double& g) { c = n.around(middle, by), g = 8; }; };
    const auto gpu = [&](double middle, double by) { return [&n, middle, by](double, double& c, double& g) { c = 8, g = n.around(middle, by); }; };

    Shown s = play(120, 60, cpu(6, 1));
    check(s.rate == 60 && s.even > 0.99, "light: 60 a second", s.even);
    s = play(120, 60, cpu(30, 3));
    check(s.rate == 30 && s.even > 0.99, "30 ms of the title's own work: 30 a second", s.even);
    s = play(120, 120, gpu(22, 3));
    check(s.rate == 40 && s.even > 0.98, "22 ms of the GPU: 40 a second, although the title does not see that 60 cannot be", s.even);
    check(play(120, 120, gpu(22, 3), false).even < 0.6, "which without the steady rate come unevenly");
    s = play(120, 600, gpu(29, 3));
    check(s.rate == 30 && s.even > 0.99, "29 ms of the GPU: 30 a second", s.even);
    check(s.changes <= 18, "a rate that does not hold is tried less and less often", s.changes);
    s = play(60, 60, gpu(22, 3));
    check(s.rate == 30 && s.even > 0.97, "the same on a display of 60 Hz: 30 a second", s.even);
    s = play(120, 60, cpu(38, 5));
    check(s.rate == 24 && s.even > 0.97, "38 ms: 24 a second", s.even);
    check(play(120, 60, cpu(38, 5), false).even < 0.6, "which without the steady rate come unevenly");
    s = play(120, 200, [&](double t, double& c, double& g) { c = 5, g = n.around(t < 40 || t > 80 ? 12 : 38, 2); });
    check(s.rate == 60 && s.even > 0.96, "a light place, a heavy one, a light one: 60 a second again at the end", s.even);
}

}  // namespace

int main() {
    rates();
    falls_and_climbs();
    one_long_frame();
    whole_way();
    std::printf("steady_rate_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
