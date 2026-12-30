// Where the renderer ends a run for want of memory. Plain C++, checked by tests/footprint_cap_test.cpp.
#pragma once

#include <cstdint>

namespace leonida {

// iOS moves the limit of an app while it runs, so with a `margin` the cap follows it: `available` is what iOS still gives (0: it does not
// say, or nothing is left), `cap` the one before.
inline std::uint64_t footprint_cap(std::uint64_t cap, std::uint64_t margin, std::uint64_t footprint, std::uint64_t available) {
    const std::uint64_t limit = footprint + available;
    return margin && available && limit > 2 * margin ? limit - margin : cap;
}

}  // namespace leonida
