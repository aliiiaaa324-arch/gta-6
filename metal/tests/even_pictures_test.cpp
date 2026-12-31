// Slow pictures shown evenly (even_pictures.h): a made-up title whose pictures take differing times, the GPU behind it and a display that has three
// pictures, all on a clock of the test's own. What this proves: how even they come, that none is lost by it, and how much later they are seen. What it
// does not: the times of the real title, or the display of a phone.
#include "../src/even_pictures.h"

#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>

using leonida::EvenPictures;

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
    double around(double middle, double by) { return middle + by * (next() + next() + next() - 1.5) * 2; }   // `by`: its deviation
};

struct Shown {
    double rate = 0;    // pictures a second
    double change = 0;  // how much longer or shorter a picture stays up than the one before, of the usual time
    double late = 0;    // ms from the start of its work to the display
};

// Milliseconds of the title's own work and of the GPU's for picture k at t seconds.
using Load = std::function<void(double t, int k, double& cpu, double& gpu)>;

Shown play(const Load& load, bool even, double seconds = 240, double hz = 120) {
    EvenPictures pictures;
    const double refresh = 1 / hz, way = 0.012;
    std::vector<double> ready, up, held;
    double now = 0, late = 0;
    for (std::size_t k = 0; now < seconds; ++k) {
        double cpu = 0, gpu = 0;
        load(now, int(k), cpu, gpu);
        if (k >= 2) now = std::max(now, ready[k - 2]);  // two frames in flight
        const double began = now;
        held.push_back(even ? pictures.hold(refresh) : 0);
        now += cpu / 1000;
        double done = std::max(std::max(k ? ready[k - 1] : 0, began + cpu / 6000) + gpu / 1000, now + 0.002);
        if (k >= 3) done = std::max(done, up[k - 2]);  // no picture to draw into before the display has given one back
        ready.push_back(done);
        up.push_back(std::ceil((std::max(done + way, k ? up[k - 1] + held[k] : 0)) / refresh - 1e-6) * refresh);
        late += up[k] - began;
        if (k >= 2) pictures.shown(held[k - 2], ready[k - 2], up[k - 2]);
    }
    Shown out;
    const std::size_t n = up.size();
    out.rate = double(n - 1) / (up[n - 1] - up[0]);
    out.late = 1000 * late / double(n);
    for (std::size_t k = 2; k < n; ++k) out.change += std::fabs((up[k] - up[k - 1]) - (up[k - 1] - up[k - 2]));
    out.change *= out.rate / double(n - 2);
    return out;
}

void compare(const char* what, const Load& load, double change, double later, double rate = 0.99) {
    const Shown before = play(load, false), after = play(load, true);
    std::printf("%-28s %5.2f -> %5.2f a second, changes %4.1f -> %4.1f %%, seen after %4.0f -> %4.0f ms\n", what, before.rate, after.rate, before.change * 100,
                after.change * 100, before.late, after.late);
    check(after.change < before.change * change, what, after.change / before.change);
    check(after.rate > before.rate * rate, "no picture is lost", after.rate / before.rate);
    check(after.late < before.late + later, "seen a little later", after.late - before.late);
}

}  // namespace

int main() {
    Noise n;
    const auto gpu = [&](double middle, double by) { return [&n, middle, by](double, int, double& c, double& g) { c = middle / 4, g = n.around(middle, middle * by); }; };
    compare("GPU 330 ms", gpu(330, 0.08), 0.5, 80);
    compare("GPU 330 ms, very uneven", gpu(330, 0.15), 0.5, 150);
    compare("GPU 200 ms", gpu(200, 0.08), 0.5, 50);
    compare("GPU 110 ms", gpu(110, 0.10), 0.5, 40);
    compare("the title's own 250 ms", [&](double, int, double& c, double& g) { c = n.around(250, 25), g = 150; }, 0.5, 80);
    compare("light and heavy places", [&](double t, int, double& c, double& g) { c = 90, g = n.around(int(t / 20) % 2 ? 480 : 260, 25); }, 0.6, 200, 0.96);
    compare("shaders being made", [&](double, int k, double& c, double& g) { c = k % 20 ? 90 : 800, g = n.around(300, 20); }, 0.7, 120);

    // Faster than 15 a second the rate is held elsewhere, and a film or a loading screen at less than one is let alone.
    EvenPictures fast, slow, some;
    for (int i = 0; i < 40; ++i) fast.shown(0, 1 + i * 0.05, 1.01 + i * 0.05), slow.shown(0, 1 + i * 0.9, 1.01 + i * 0.9), some.shown(0, 1 + i * 0.3, 1.01 + i * 0.3);
    check(fast.hold(1 / 120.0) == 0, "20 a second: nothing is held", fast.hold(1 / 120.0));
    check(slow.hold(1 / 120.0) == 0, "one a second: nothing is held", slow.hold(1 / 120.0));
    check(some.hold(1 / 120.0) > 0.28 && some.hold(1 / 120.0) < 0.3, "3 a second: nearly as long as they take", some.hold(1 / 120.0));
    some.shown(0, 60, 60.01);
    check(some.hold(1 / 120.0) == 0, "after a pause: as ready", some.hold(1 / 120.0));
    some.shown(0, 0, 0);
    check(some.hold(1 / 120.0) == 0, "one that was not shown", some.hold(1 / 120.0));
    std::printf("even_pictures_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
