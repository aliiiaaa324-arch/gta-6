#pragma once
// The memory budget on iOS, as a pure function so it can be tested without a phone.
//
// macOS decides the budget from physical memory (less an OS reserve) and from what is free right now. An iPhone app has no such
// freedom: the system ends the process when its footprint reaches a per-process limit that depends on the device, the
// increased-memory-limit entitlement and what else is running. os_proc_available_memory() reports how much more this process may
// allocate before that happens, so (own footprint + available) is the limit as the system sees it right now. The budget keeps a
// margin below it: the title's allocations come in bursts, and the system ends the app without a warning.
#include <algorithm>
#include <cstdint>

#include "governor.h"

namespace host::governor {

constexpr uint64_t kIosMinBudget = 1ull << 30;

// `proc_available` is os_proc_available_memory() (0 when the call is not available or reports nothing). Returns false (and
// leaves `out` untouched) when there is nothing to go on.
inline bool ios_budget(uint64_t physical, uint64_t own_footprint, uint64_t proc_available, Budget* out) {
    if (!proc_available) return false;
    Budget b;
    b.physical = physical;
    b.process_limit = own_footprint + proc_available;
    b.os_reserve = physical > b.process_limit ? physical - b.process_limit : 0;
    b.static_ceiling = b.process_limit;
    b.available_now = proc_available;
    const uint64_t margin = std::max<uint64_t>(256ull << 20, b.process_limit / 12);  // about 8 %, at least 256 MiB
    b.dynamic_ceiling = b.process_limit > margin ? b.process_limit - margin : 0;
    b.budget = std::max(kIosMinBudget, b.dynamic_ceiling);
    *out = b;
    return true;
}

}  // namespace host::governor
