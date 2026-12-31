#include "../HeatRule.h"

#include <cstdio>

using via::app::HeatRule;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    HeatRule r;
    CHECK(r.step(0, 0) == 0 && r.step(1, 10) == 0);
    CHECK(r.step(2, 20) == 2);
    CHECK(r.step(3, 21) == 3);          // at once
    CHECK(r.step(2, 22) == 3 && r.step(2, 80) == 3);
    CHECK(r.step(2, 82) == 2);          // a step at a time, and not under what the heat asks for
    CHECK(r.step(2, 500) == 2);
    CHECK(r.step(1, 510) == 2 && r.step(1, 559) == 2);
    CHECK(r.step(1, 561) == 1 && r.step(0, 600) == 1);
    CHECK(r.step(2, 610) == 2);         // hot again
    CHECK(r.step(0, 669) == 2 && r.step(0, 671) == 1 && r.step(0, 732) == 0 && r.step(0, 9000) == 0);
    std::printf("heat_rule_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
