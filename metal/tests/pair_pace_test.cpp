// Host test of src/pair_pace.h: a display of 120 pictures a second that shows what the rule asks for.
#include "../src/pair_pace.h"

#include <cmath>
#include <cstdio>

using leonida::PairFloor;
using leonida::PairPace;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    constexpr double kRefresh = 1.0 / 120;
    for (const double took : {0.2, 0.15, 0.1, 0.05, 1.0 / 30}) {
        PairPace p;
        double end = 100, free = 0, longest_wait = 0, made = 0, least = 1e9, most = 0, before = 0;
        for (int i = 0; i < 200; ++i, end += took * (i % 2 ? 1.1 : 0.9)) {
            const double half = p.next(end, kRefresh);
            CHECK(i >= 3 || half == 0);
            for (int k = half > 0 ? 2 : 1; k; --k) {  // the made one, then the title's
                const double shown = std::ceil(std::max(end, free) / kRefresh - 1e-6) * kRefresh;
                free = shown + half;
                longest_wait = std::max(longest_wait, shown - end);
                if (i > 20 && before) least = std::min(least, shown - before), most = std::max(most, shown - before);
                before = shown;
            }
            made += half > 0;
        }
        CHECK(made == 197);
        CHECK(longest_wait < took * 0.8 + 2 * kRefresh);  // they do not queue up
        CHECK(least > took * 0.25 && most < took * 0.8 + 2 * kRefresh);
    }
    PairPace p;
    double end = 5;
    for (int i = 0; i < 10; ++i) p.next(end += 0.004, kRefresh);
    CHECK(p.next(end += 0.004, kRefresh) == 0);  // the title fills the display itself
    for (int i = 0; i < 10; ++i) p.next(end += 0.1, kRefresh);
    CHECK(p.next(end += 0.1, kRefresh) > 0);
    CHECK(p.next(end += 3, kRefresh) == 0 && p.next(end += 0.1, kRefresh) == 0);  // a loading screen: from the start again
    CHECK(p.next(end, kRefresh) == 0);
    CHECK(p.typical() == 0);
    for (int i = 0; i < 10; ++i) p.next(end += 0.05, kRefresh);
    CHECK(std::fabs(p.typical() - 0.05) < 1e-9);

    PairFloor f;  // no floor: always; a floor of 30: off below it, and on again only clearly above it
    CHECK(f.allows(1.0, 0) && f.allows(0.001, 0));
    CHECK(f.allows(0, 30));                                // not known yet: as before
    CHECK(f.allows(1.0 / 31, 30) && !f.allows(1.0 / 29, 30));
    CHECK(!f.allows(1.0 / 32, 30) && !f.allows(1.0 / 34, 30));  // within the margin
    CHECK(f.allows(1.0 / 35, 30) && f.allows(1.0 / 31, 30));
    CHECK(!f.allows(1.0 / 15, 20) && f.allows(1.0 / 24, 20));
    CHECK(f.allows(1.0 / 5, 0));                           // taken away: at once
    std::printf("pair_pace_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
