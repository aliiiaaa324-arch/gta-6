// The rule of footprint_cap.h. Plain C++: runs on Linux, macOS and in CI's host tests.
#include "footprint_cap.h"

#include <cstdio>

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using leonida::footprint_cap;
    constexpr std::uint64_t mib = 1ull << 20, margin = 300 * mib;
    CHECK(footprint_cap(6355 * mib, margin, 2 * mib, 6653 * mib) == 6355 * mib);
    CHECK(footprint_cap(6355 * mib, margin, 6300 * mib, 1891 * mib) == 7891 * mib);  // iOS gives more
    CHECK(footprint_cap(7891 * mib, margin, 6000 * mib, 655 * mib) == 6355 * mib);   // and takes it back
    CHECK(footprint_cap(6355 * mib, margin, 6700 * mib, 0) == 6355 * mib);           // nothing left: the last cap ends the run
    CHECK(footprint_cap(6355 * mib, 0, 2 * mib, 9000 * mib) == 6355 * mib);          // a fixed cap
    CHECK(footprint_cap(0, margin, 1 * mib, 1 * mib) == 0);
    std::printf("footprint_cap_test: %d failed\n", g_failed);
    return g_failed ? 1 : 0;
}
