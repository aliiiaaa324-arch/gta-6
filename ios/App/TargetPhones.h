#pragma once

// The two phones this port is built for, and what this phone's memory means for each phase of the title.
//
// Targets: iPhone 17 Pro Max and iPhone 18 Pro Max. Nothing else is tuned or tested for; other phones are not blocked, the
// app just says so. classify_phone() names the phone from its machine identifier (hw.machine). The memory the title needs
// was measured on a Mac under Rosetta (host/src/governor/STATUS.md); the phone's side is what iOS lets this app hold
// (resident size + os_proc_available_memory), measured on the phone. Both phones are reported to have 12 GB of RAM, but
// Apple does not publish it, so nothing here assumes it: evaluate_memory_fit() takes the measured figure.
//
// Plain C++, no Foundation: tests/target_phones_test.cpp runs on Linux and macOS as well.

#include <cstdint>
#include <string>
#include <vector>

namespace via::app {

enum class Phone {
    Iphone17ProMax,
    Iphone18ProMax,
    NewerIphone,  // an identifier newer than the 17 Pro Max that the table does not list (the table may be incomplete)
    OtherIphone,  // an older iPhone, or another 17-series model (17 Pro, 17, Air)
    Simulator,    // the machine string carries the " (simulator)" suffix that DeviceInfo adds
    NotAnIphone
};

struct PhoneMatch {
    Phone phone = Phone::NotAnIphone;
    std::string name;        // "iPhone 17 Pro Max", "iPhone 18 Pro Max", or what to call it otherwise
    std::string identifier;  // "iPhone18,2", without the simulator suffix
    // True for the two phones this port is built for.
    bool target() const { return phone == Phone::Iphone17ProMax || phone == Phone::Iphone18ProMax; }
};

// `machine` is uname's machine string ("iPhone18,2"); in the Simulator DeviceInfo passes "<simulated model> (simulator)".
PhoneMatch classify_phone(const std::string& machine);

// One phase of the title and what it held on the Mac: the lowest and highest footprint seen in the measured runs.
struct MemoryPhase {
    const char* key;    // landing, story, world
    const char* title;  // for people
    uint64_t need_low;
    uint64_t need_high;
};
const std::vector<MemoryPhase>& memory_phases();

enum class Fit {
    Fits,      // at least the highest footprint seen plus 10 % for the app's own UI and the GPU driver
    Tight,     // at least the lowest footprint seen: it may fit, with little or no room
    TooSmall,  // less than the lowest footprint seen
    Unknown    // the phone's limit is not known (Simulator, or iOS did not answer)
};

struct FitRow {
    std::string key;
    std::string title;
    Fit fit = Fit::Unknown;
    std::string detail;
};

Fit fit_of(uint64_t may_hold_bytes, const MemoryPhase& phase);

// How much of the open world's footprint on that Mac was the title's own memory (d3d12_metal/STATUS.md, the run ten-a: 5,940 to 5,990 MiB).
// The phone keeps it in a file, which its kernel does not count (include/gta6rt/file_memory.hpp).
constexpr uint64_t kTitleMemoryInWorld = 5940ull << 20;

// One row per phase, in order. `may_hold_bytes` is what this app may hold in total: its resident size plus what iOS says it may
// still allocate. 0 means not known.
std::vector<FitRow> evaluate_memory_fit(uint64_t may_hold_bytes);

// The one-word answer for the Readiness card: Fits when every phase fits, TooSmall when the landing page or story load does
// not fit, Unknown when the limit is not known, Tight otherwise (the menus and story load fit, the open world is not sure).
Fit overall_fit(const std::vector<FitRow>& rows);

const char* fit_name(Fit f);  // "fits", "tight", "too small", "not measured"

// The section of the copied report: the phone, its memory, one line per phase.
std::string format_target_report(const PhoneMatch& phone, uint64_t physical_bytes, uint64_t may_hold_bytes,
                                 const std::vector<FitRow>& rows);

}  // namespace via::app
