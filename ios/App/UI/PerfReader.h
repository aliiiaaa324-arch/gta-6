#pragma once

// What the engine and the phone count, read for the performance panel and the frame test.

#include <cstdint>

#include "PerfMeter.h"

namespace via::app {

class PerfReader {
public:
    PerfReader();  // the frames shown from now on
    PerfReading read(bool everything);  // the new frames; with `everything` the load as well
private:
    std::uint64_t seen_;
};

std::uint64_t app_footprint();  // what iOS counts against the app's limit

}  // namespace via::app
