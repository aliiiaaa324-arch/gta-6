#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>

// Which batches can share one pass over the title's memory.
//
// Before a batch runs, the copies that the GPU reads in the title's place (console descriptor heaps, title windows) have to hold every
// write the title made before the batch could start: before it was handed over, and before the Signals it waited for. A pass over that
// memory takes milliseconds and batches come in bursts, so one pass serves every batch that had arrived when it began. Arrivals and
// beginnings are numbered by one clock.
//
// A batch that waited for another queue has not arrived when that queue's Signal reaches the GPU, but when the Signal was handed over
// (and what came before it on its queue, and the Signals those waited for): the title wrote nothing for it in between. So queues that
// wait for each other share passes too.
namespace leonida {

class RefreshClock {
public:
    // The number of this moment. Who takes a number sees what others wrote before they took a smaller one.
    std::uint64_t tick() { return now_.fetch_add(1, std::memory_order_acq_rel) + 1; }

private:
    std::atomic<std::uint64_t> now_{0};
};

// When an operation of a queue has arrived that leaves the queue's line now. `handed`: the moment of its hand-over. `last`: what this
// gave for the one before it on the queue. `waits`: the fences it waited for, whose Signals came with their own arrival (QueueHolds); a
// fence nothing is known of counts as signalled just now.
template <class Holds, class Fences>
std::uint64_t arrival(RefreshClock& clock, const Holds& holds, const Fences& waits, std::uint64_t last, std::uint64_t handed) {
    std::uint64_t at = std::max(last, handed);
    for (const auto& fence : waits) {
        std::uint64_t signalled = 0;
        if (!holds.arrival(fence, signalled)) return clock.tick();
        at = std::max(at, signalled);
    }
    return at;
}

// The passes over one kind of copies, one at a time under a lock of their owner.
class RefreshPasses {
public:
    // Whether a pass that began after `arrived` is complete, so that the batch goes without its own. Needs no lock.
    bool cover(std::uint64_t arrived) {
        if (!covers(arrived)) return false;
        shared_.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    // The same, asked ahead of time: not counted.
    bool covers(std::uint64_t arrived) const { return began_.load(std::memory_order_acquire) > arrived; }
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

// How close passes may follow each other. Batches that come one by one would have a pass each, and the thread that makes them and its
// helpers would do little else. So while the GPU has batches to go on with, a pass lets the time of an average one go by after the last
// for each of them, up to kBatches, and whoever arrives until then shares it. With nothing to do for the GPU none waits: who hands over
// one batch and waits for it is not made to wait longer. Times in nanoseconds of any one clock.
class PassPace {
public:
    static constexpr std::int64_t kLeast = 4'000'000;  // an average pass counts for no less: short ones would only come more often
    static constexpr std::int64_t kMost = 6'000'000;   // and for no more
    static constexpr std::uint64_t kBatches = 3;       // so the longest anyone waits is this many times as much
    // For a processor that is to have less to do (GTA6RT_METAL_PASS_REST): passes further apart, and a moment between them for an idle chip too. Every
    // batch still has the pass it needs, a few milliseconds later.
    static constexpr std::int64_t kRestedLeast = 8'000'000, kRestedMost = 10'000'000, kRestedIdle = 4'000'000;

    explicit PassPace(bool rested = false) : rested_(rested) {}

    void began() { running_.fetch_add(1, std::memory_order_relaxed); }
    void ended(std::int64_t began, std::int64_t now) {
        const std::int64_t took = std::max<std::int64_t>(now - began, 0), before = average_.load(std::memory_order_relaxed);
        average_.store(before ? before + (took - before) / 8 : took, std::memory_order_relaxed);
        ended_.store(now, std::memory_order_relaxed);
        running_.fetch_sub(1, std::memory_order_relaxed);
    }
    // When the next one may begin, as things are `now` (a pass that runs now ends at a time of its own: to be asked again).
    std::int64_t due(std::int64_t now, std::uint64_t in_flight) const {
        if (!in_flight && !rested_) return now;
        const std::int64_t rest = in_flight ? std::clamp(average_.load(std::memory_order_relaxed), rested_ ? kRestedLeast : kLeast, rested_ ? kRestedMost : kMost) *
                                                  std::int64_t(std::min(in_flight, kBatches))
                                            : kRestedIdle;
        return (running_.load(std::memory_order_relaxed) > 0 ? now : ended_.load(std::memory_order_relaxed)) + rest;
    }
    std::int64_t average() const { return average_.load(std::memory_order_relaxed); }

private:
    const bool rested_;
    std::atomic<std::int64_t> average_{0}, ended_{0};
    std::atomic<int> running_{0};
};

// GTA6RT_METAL_PASS_REST=1 (off; in the app: Rest the processor).
inline bool passes_rested() {
    const char* v = std::getenv("GTA6RT_METAL_PASS_REST");
    return v && *v == '1';
}

// Work that is wanted about twice a picture, asked for more often than that. One thread at a time; times in nanoseconds.
class PicturePace {
public:
    static constexpr std::int64_t kMost = 50'000'000;     // no longer between two rounds than this, however long a picture takes
    static constexpr std::int64_t kWindow = 500'000'000;  // what a picture takes is measured over this long

    // Whether a round is due `now`, when `pictures` have been shown in all. It then counts as done. While none is shown, one always is.
    bool due(std::int64_t now, std::uint64_t pictures) {
        if (!since_ || now - since_ >= kWindow) {
            const std::uint64_t shown = since_ ? pictures - from_ : 0;
            half_ = shown ? std::min((now - since_) / std::int64_t(2 * shown), kMost) : 0;
            since_ = now;
            from_ = pictures;
        }
        if (now - last_ < half_) return false;
        last_ = now;
        return true;
    }

private:
    std::int64_t since_ = 0, last_ = 0, half_ = 0;
    std::uint64_t from_ = 0;
};

}  // namespace leonida
