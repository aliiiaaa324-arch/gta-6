#pragma once

#include <atomic>
#include <cstdint>

// Which batches can share one pass over the title's memory.
//
// Before a batch runs, the copies that the GPU reads in the title's place (console descriptor heaps, title windows) have to hold every
// write the title made before the batch could start: before it was handed over, and before the Signals it waited for. A pass over that
// memory takes milliseconds and batches come in bursts, so one pass serves every batch that had arrived when it began. Arrivals and
// beginnings are numbered by one clock.
namespace leonida {

class RefreshClock {
public:
    // The number of this moment. Who takes a number sees what others wrote before they took a smaller one.
    std::uint64_t tick() { return now_.fetch_add(1, std::memory_order_acq_rel) + 1; }

private:
    std::atomic<std::uint64_t> now_{0};
};

// The passes over one kind of copies, one at a time under a lock of their owner.
class RefreshPasses {
public:
    // Whether a pass that began after `arrived` is complete, so that the batch goes without its own. Needs no lock.
    bool cover(std::uint64_t arrived) {
        if (began_.load(std::memory_order_acquire) <= arrived) return false;
        shared_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    // The pass that began at `began` is complete.
    void completed(std::uint64_t began) {
        began_.store(began, std::memory_order_release);
        made_.fetch_add(1, std::memory_order_relaxed);
    }

    std::uint64_t made() const { return made_.load(std::memory_order_relaxed); }
    std::uint64_t shared() const { return shared_.load(std::memory_order_relaxed); }  // batches that went without

private:
    std::atomic<std::uint64_t> began_{0}, made_{0}, shared_{0};
};

}  // namespace leonida
