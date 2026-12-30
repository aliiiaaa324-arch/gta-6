// The rule of draw_wait.h. Plain C++: runs on Linux, macOS and in CI's host tests.
#include "draw_wait.h"

#include <cstdio>
#include <initializer_list>

using namespace leonida;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) ++g_failed, std::printf("line %d: %s\n", __LINE__, #c); } while (0)

int main() {
    CHECK(draw_wait_of(nullptr) == DrawWait::always && draw_wait_of("") == DrawWait::always && draw_wait_of("1") == DrawWait::always);
    CHECK(draw_wait_of("0") == DrawWait::never && draw_wait_of("once") == DrawWait::once);
    for (std::uint32_t n = 0; n <= 8; ++n)
        for (const bool depth : {false, true}) {
            CHECK(draw_waits(DrawWait::always, n, depth));
            CHECK(!draw_waits(DrawWait::never, n, depth));
            CHECK(draw_waits(DrawWait::once, n, depth) == !(n >= 3 && depth));
        }
    std::printf("draw_wait_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
