// Host access to title memory that may be numbers only (os.h, gta6rt_vm_set_outside): the bytes are reached run by run through the
// address the host has them at. Every other address goes straight through, after one test.
#pragma once

#include <gta6rt/os.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace gta6rt {

// fn(to, from, bytes) for each run of [from, from + bytes) copied or compared with [to, to + bytes); false when fn says so, or when
// nothing is mapped at an address.
template <class F>
bool host_runs(void* to, const void* from, std::size_t bytes, F fn) {
    const auto t = reinterpret_cast<std::uintptr_t>(to), f = reinterpret_cast<std::uintptr_t>(from);
    const bool to_outside = gta6rt_vm_outside_overlaps(t, t + bytes), from_outside = gta6rt_vm_outside_overlaps(f, f + bytes);
    if (!to_outside && !from_outside) return fn(to, from, bytes);
    for (std::size_t done = 0; done < bytes;) {
        void* a = reinterpret_cast<void*>(t + done);
        void* b = reinterpret_cast<void*>(f + done);
        std::uint64_t run_a = bytes - done, run_b = bytes - done;
        if (to_outside && !(a = gta6rt_vm_outside_host(a, &run_a))) return false;
        if (from_outside && !(b = gta6rt_vm_outside_host(b, &run_b))) return false;
        const std::size_t n = std::min<std::uint64_t>({run_a, run_b, bytes - done});
        if (!n || !fn(a, b, n)) return false;
        done += n;
    }
    return true;
}

}  // namespace gta6rt
