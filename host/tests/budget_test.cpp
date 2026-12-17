// Host test of the iOS memory budget (host/src/governor/budget.h): the arithmetic that turns what the system says about the
// app's memory limit into the governor's budget. Plain C++, no engine.
#include "../src/governor/budget.h"

#include <cstdio>

using namespace host::governor;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static constexpr uint64_t GiB = 1ull << 30, MiB = 1ull << 20;

int main() {
    Budget b;
    // Nothing to go on: no change, so the caller falls back to the macOS rule.
    b.budget = 123;
    CHECK(!ios_budget(12 * GiB, 1 * GiB, 0, &b));
    CHECK(b.budget == 123);

    // A phone that lets the app hold 9 GiB in total, 1 GiB already in use.
    CHECK(ios_budget(12 * GiB, 1 * GiB, 8 * GiB, &b));
    CHECK(b.process_limit == 9 * GiB);
    CHECK(b.physical == 12 * GiB);
    CHECK(b.os_reserve == 3 * GiB);
    CHECK(b.available_now == 8 * GiB);
    CHECK(b.static_ceiling == 9 * GiB);
    CHECK(b.budget < b.process_limit);
    CHECK(b.budget == b.process_limit - b.process_limit / 12);  // the 8 % margin (above 256 MiB here)
    CHECK(b.budget > 8 * GiB && b.budget < 8.5 * double(GiB));
    CHECK(!b.fixed);

    // The budget follows the limit when the system lowers it (another app, a thermal event) or raises it.
    Budget lo, hi;
    CHECK(ios_budget(12 * GiB, 1 * GiB, 4 * GiB, &lo));
    CHECK(ios_budget(12 * GiB, 1 * GiB, 10 * GiB, &hi));
    CHECK(lo.budget < b.budget && b.budget < hi.budget);

    // Small limit: the margin is at least 256 MiB; the floor is 1 GiB.
    CHECK(ios_budget(8 * GiB, 0, 2 * GiB, &b));
    CHECK(b.budget == 2 * GiB - 256 * MiB);
    CHECK(ios_budget(8 * GiB, 0, 512 * MiB, &b));
    CHECK(b.dynamic_ceiling == 512 * MiB - 256 * MiB);
    CHECK(b.budget == kIosMinBudget);

    // A limit above physical memory (cannot happen on a phone, but must not underflow).
    CHECK(ios_budget(4 * GiB, 5 * GiB, 5 * GiB, &b));
    CHECK(b.os_reserve == 0);
    CHECK(b.process_limit == 10 * GiB);

    // The title's measured needs are the caller's constants; the struct carries them untouched.
    CHECK(b.title_s == 0 && b.title_x == 0 && b.host_add == 0);

    std::printf("budget_test: %d of %d checks failed\n", g_failed, g_checks);
    return g_failed ? 1 : 0;
}
