// Batches that share a pass over the title's memory still see every write made before they arrived. Threads in place of the title write
// numbers and hand batches over; threads in place of the queues bring copies up to date and check them.
#include "refresh_order.h"

#include <array>
#include <cstdio>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<int> failed{0}, checks{0};
void check(bool ok, const char* what) {
    ++checks;
    if (!ok && ++failed <= 20) std::printf("FAILED: %s\n", what);
}

void by_hand() {
    leonida::RefreshClock clock;
    leonida::RefreshPasses passes;
    const auto a = clock.tick(), b = clock.tick();
    check(a < b, "the clock counts up");
    check(!passes.cover(a), "no pass yet");
    const auto first = clock.tick();
    const auto late = clock.tick();  // arrived while the pass runs
    check(!passes.cover(a), "a pass that is not complete covers nothing");
    passes.completed(first);
    check(passes.cover(a) && passes.cover(b), "a pass covers all that arrived before it began");
    check(!passes.cover(late), "and none that arrived later");
    passes.completed(clock.tick());
    check(passes.cover(late), "which the next one covers");
    check(passes.made() == 2 && passes.shared() == 3, "two passes, and three batches that went without one of their own");
}

struct Batch {
    std::size_t cell;
    std::uint64_t value, arrived;
};
struct Queue {
    std::mutex mutex;
    std::deque<Batch> batches;
    bool closed = false;
};

void in_threads() {
    constexpr std::size_t kCells = 64, kTitleThreads = 3, kQueues = 2, kWaiting = 16;
    constexpr std::uint64_t kBatches = 20000;
    std::array<std::atomic<std::uint64_t>, kCells> title{}, copy{};
    leonida::RefreshClock clock;
    leonida::RefreshPasses passes;
    std::mutex copies;
    std::array<Queue, kQueues> queues;

    std::vector<std::thread> threads;
    for (std::size_t t = 0; t < kTitleThreads; ++t)
        threads.emplace_back([&, t] {
            for (std::uint64_t n = 1; n <= kBatches; ++n) {
                const std::size_t cell = t + kTitleThreads * (n % 20);  // its own cells
                title[cell].store(n, std::memory_order_relaxed);
                const Batch batch{cell, n, clock.tick()};
                Queue& q = queues[n / 8 % kQueues];
                std::unique_lock lock(q.mutex);
                q.batches.push_back(batch);
                while (q.batches.size() >= kWaiting) {  // so that writes and passes go on side by side
                    lock.unlock();
                    std::this_thread::yield();
                    lock.lock();
                }
            }
        });
    std::vector<std::thread> workers;
    for (Queue& q : queues)
        workers.emplace_back([&] {
            for (;;) {
                Batch batch;
                {
                    std::unique_lock lock(q.mutex);
                    if (q.batches.empty()) {
                        if (q.closed) return;
                        lock.unlock();
                        std::this_thread::yield();
                        continue;
                    }
                    batch = q.batches.front();
                    q.batches.pop_front();
                }
                if (!passes.cover(batch.arrived)) {
                    std::lock_guard lock(copies);
                    if (!passes.cover(batch.arrived)) {
                        const auto began = clock.tick();
                        for (std::size_t i = 0; i < kCells; ++i) {
                            copy[i].store(title[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
                            if (i == kCells / 2) std::this_thread::yield();
                        }
                        passes.completed(began);
                    }
                }
                check(copy[batch.cell].load(std::memory_order_relaxed) >= batch.value, "a batch sees what was written before it");
            }
        });
    for (auto& t : threads) t.join();
    for (Queue& q : queues) {
        std::lock_guard lock(q.mutex);
        q.closed = true;
    }
    for (auto& t : workers) t.join();
    check(passes.made() + passes.shared() == kTitleThreads * kBatches, "every batch made a pass or shared one");
    std::printf("%llu batches had %llu passes\n", static_cast<unsigned long long>(kTitleThreads * kBatches),
                static_cast<unsigned long long>(passes.made()));
}

}  // namespace

int main() {
    by_hand();
    in_threads();
    std::printf("refresh_order_test: %d checks, %d failed\n", checks.load(), failed.load());
    return failed ? 1 : 0;
}
