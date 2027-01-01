// When a batch has arrived (leonida::arrival over QueueHolds), for queues that wait for each other and for the title's processor: a pass
// over the title's memory that began later holds every write the batch may count on. Once against the order that Direct3D gives, with
// random queues, fences and waits; once with threads in place of the title and of the queues' workers, whose passes are kept apart
// (PassPace).
#include "queue_holds.h"
#include "refresh_order.h"

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <random>
#include <thread>
#include <vector>

namespace {

std::atomic<long> checks{0}, failed{0};
void check(bool ok, const char* what) {
    ++checks;
    if (!ok && ++failed <= 20) std::printf("FAILED: %s\n", what);
}

using Holds = leonida::QueueHolds<int>;

// ---- against the order that Direct3D gives ----

struct Model {
    struct Signalled {
        std::uint64_t value, seen;
    };
    leonida::RefreshClock clock;
    Holds holds;
    std::uint64_t writes = 0;                          // the title's writes so far
    std::vector<std::uint64_t> writes_at{0};           // by the clock's number
    std::vector<std::vector<Signalled>> fences;        // every Signal in the order they came into effect
    long batches = 0, earlier = 0;

    std::uint64_t tick() {
        const std::uint64_t t = clock.tick();
        writes_at.resize(std::max<std::size_t>(writes_at.size(), t + 1), writes);
        writes_at[t] = writes;
        return t;
    }
};

struct Op {
    bool signal = false;
    int fence = 0;
    std::uint64_t value = 0, handed = 0, written = 0;
    std::vector<int> waits;
    std::vector<std::uint64_t> wait_values;
    std::uint64_t arrived = 0, seen = 0;  // once it has left the line of the held
};

struct Queue final : Holds::Holder {
    Model& m;
    std::deque<Op> held, ready;  // ready: released, to be run by the queue's worker, whenever that comes to it
    std::vector<int> waits;
    std::vector<std::uint64_t> wait_values;
    std::uint64_t last = 0, seen = 0;  // what arrival() gave, and the writes the operations so far may count on

    explicit Queue(Model& model) : m(model) { m.holds.attach(this); }
    ~Queue() { m.holds.detach(this); }

    void hand_over(Op op) {
        op.handed = m.tick();
        op.written = m.writes;
        op.waits = std::move(waits);
        op.wait_values = std::move(wait_values);
        waits.clear();
        wait_values.clear();
        held.push_back(std::move(op));
        m.holds.held_changed(1);
        m.holds.pump_ready();
    }
    bool release_ready() override {
        bool any = false;
        while (!held.empty()) {
            Op& op = held.front();
            bool waiting = false;
            for (std::size_t i = 0; i < op.waits.size(); ++i) waiting |= m.holds.pending(op.waits[i], op.wait_values[i]);
            if (waiting) break;
            seen = std::max(seen, op.written);
            for (std::size_t i = 0; i < op.waits.size(); ++i)
                for (const Model::Signalled& s : m.fences[std::size_t(op.waits[i])])
                    if (s.value >= op.wait_values[i]) {  // the first that let it go
                        seen = std::max(seen, s.seen);
                        break;
                    }
            op.arrived = last = leonida::arrival(m.clock, m.holds, op.waits, last, op.handed);
            op.seen = seen;
            ready.push_back(std::move(op));
            held.pop_front();
            any = true;
        }
        return any;
    }
    void run_one() {
        if (ready.empty()) return;
        const Op op = std::move(ready.front());
        ready.pop_front();
        if (op.signal) {
            if (m.holds.would_signal(op.fence, op.value)) {
                m.fences[std::size_t(op.fence)].push_back({op.value, op.seen});
                m.holds.signaled(op.fence, op.value, op.arrived);
            }
        } else {
            ++m.batches;
            m.earlier += m.writes_at[op.arrived] < m.writes;
            check(m.writes_at[op.arrived] >= op.seen, "a pass after the arrival holds all the batch may count on");
        }
        m.holds.held_changed(-1);
        m.holds.pump_ready();
    }
    void discard_waiting_on(int) override {}
    std::uint64_t oldest_held_seq() override { return 0; }
};

void in_order() {
    std::mt19937_64 random(1);
    const auto below = [&](std::uint64_t n) { return random() % n; };
    long batches = 0, earlier = 0;
    for (int round = 0; round < 300; ++round) {
        Model m;
        const int fences = 1 + int(below(5));
        m.fences.resize(std::size_t(fences));
        for (int f = 0; f < fences; ++f) m.holds.add_fence(f, 0);
        std::vector<std::uint64_t> promised(std::size_t(fences), 0);  // the highest value a Signal was handed over for
        std::deque<Queue> queues;
        for (std::uint64_t q = 0, n = 1 + below(4); q < n; ++q) queues.emplace_back(m);
        for (int step = 0; step < 400; ++step) {
            Queue& q = queues[below(queues.size())];
            const int f = int(below(std::uint64_t(fences)));
            switch (below(12)) {
            case 8: case 9: case 10: case 11: q.run_one(); break;
            case 0: case 1: ++m.writes; break;
            case 2: case 3: case 4: q.hand_over({}); break;
            case 5: {
                Op op;
                op.signal = true;
                op.fence = f;
                op.value = promised[std::size_t(f)] += 1 + below(2);
                q.hand_over(std::move(op));
                break;
            }
            case 6:  // also for a value that no Signal was handed over for yet
                q.waits.push_back(f);
                q.wait_values.push_back(promised[std::size_t(f)] + below(2));
                break;
            default: {  // the title's processor signals
                const std::uint64_t value = promised[std::size_t(f)] += 1;
                const std::uint64_t at = m.tick();
                if (m.holds.would_signal(f, value)) m.fences[std::size_t(f)].push_back({value, m.writes});
                m.holds.signaled(f, value, at);
                m.holds.pump_ready();
            }
            }
        }
        for (int f = 0; f < fences; ++f) {  // let go of whatever still waits
            m.fences[std::size_t(f)].push_back({UINT64_MAX, m.writes});
            m.holds.signaled(f, UINT64_MAX, m.tick());
            m.holds.pump_ready();
        }
        for (bool any = true; any;) {
            any = false;
            for (Queue& q : queues)
                while (!q.ready.empty()) q.run_one(), any = true;
        }
        for (const Queue& q : queues) check(q.held.empty(), "nothing is left held");
        batches += m.batches;
        earlier += m.earlier;
    }
    leonida::RefreshClock clock;
    Holds holds;
    for (int i = 0; i < 9; ++i) clock.tick();
    check(leonida::arrival(clock, holds, std::vector<int>{7}, 3, 4) == 10, "a fence nobody knows counts as signalled now");
    std::printf("%ld batches, %ld of them had arrived before the title's last write\n", batches, earlier);
    check(earlier * 10 > batches, "and that is worth something");
}

// ---- with threads ----

std::int64_t now_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// The title writes a number into a cell, hands a batch that reads it to one queue and then one that reads it after that one to another
// queue. The queues' workers bring the copies up to date as MetalQueue's do.
void in_threads(bool paced) {
    constexpr std::size_t kCells = 32, kQueues = 2;
    constexpr std::uint64_t kBatches = 4000;
    struct Batch {
        bool signal;
        std::uint64_t cell, value, handed, wait;  // wait: the value of the other queue's fence
        std::uint64_t arrived = 0;
    };
    std::array<std::atomic<std::uint64_t>, kCells> title{}, copy{};
    leonida::RefreshClock clock;
    leonida::RefreshPasses passes;
    leonida::PassPace pace;
    Holds holds;
    std::mutex copies;
    std::atomic<int> outstanding{0};
    struct Worker final : Holds::Holder {
        std::mutex mutex;
        std::condition_variable work;
        std::deque<Batch> held, ready;
        std::uint64_t last = 0;
        bool closed = false;
        int other = 0;
        leonida::RefreshClock* clock = nullptr;
        Holds* holds = nullptr;
        bool release_ready() override {
            bool any = false;
            {
                std::lock_guard lock(mutex);
                while (!held.empty() && !holds->pending(other, held.front().wait)) {
                    Batch b = held.front();
                    held.pop_front();
                    b.arrived = last = leonida::arrival(*clock, *holds, std::array<int, 1>{other}, last, b.handed);
                    ready.push_back(b);
                    any = true;
                }
            }
            if (any) work.notify_one();
            return any;
        }
        void discard_waiting_on(int) override {}
        std::uint64_t oldest_held_seq() override { return 0; }
    };
    std::array<Worker, kQueues> queues;
    for (std::size_t q = 0; q < kQueues; ++q) {
        holds.add_fence(int(q), 0);
        queues[q].other = int(1 - q);
        queues[q].clock = &clock;
        queues[q].holds = &holds;
        holds.attach(&queues[q]);
    }
    std::vector<std::thread> workers;
    for (std::size_t q = 0; q < kQueues; ++q)
        workers.emplace_back([&, q] {
            Worker& w = queues[q];
            for (;;) {
                Batch b;
                {
                    std::unique_lock lock(w.mutex);
                    w.work.wait(lock, [&] { return w.closed || !w.ready.empty(); });
                    if (w.ready.empty()) return;
                    while (paced && !w.ready.front().signal && !passes.covers(w.ready.front().arrived)) {
                        const std::int64_t now = now_ns(), until = pace.due(now, 2);
                        if (until <= now) break;
                        w.work.wait_for(lock, std::chrono::nanoseconds(std::min<std::int64_t>(until - now, 100'000)));
                    }
                    b = w.ready.front();
                    w.ready.pop_front();
                }
                if (b.signal) {
                    holds.signaled(int(q), b.value, b.arrived);
                } else {
                    if (!passes.cover(b.arrived)) {
                        std::lock_guard lock(copies);
                        if (!passes.cover(b.arrived)) {
                            pace.began();
                            const std::int64_t start = now_ns();
                            const std::uint64_t began = clock.tick();
                            for (std::size_t i = 0; i < kCells; ++i)
                                copy[i].store(title[i].load(std::memory_order_relaxed), std::memory_order_relaxed);
                            passes.completed(began);
                            pace.ended(start, now_ns());
                        }
                    }
                    check(copy[b.cell].load(std::memory_order_relaxed) >= b.value, "a batch sees what was written before it");
                }
                holds.held_changed(-1);
                outstanding.fetch_sub(1);
                holds.pump_ready();
            }
        });
    const auto hand_over = [&](std::size_t q, Batch b) {
        b.handed = clock.tick();
        outstanding.fetch_add(1);
        {
            std::lock_guard lock(queues[q].mutex);
            queues[q].held.push_back(b);
        }
        holds.held_changed(1);
        holds.pump_ready();
    };
    std::array<std::uint64_t, kQueues> fence{};
    for (std::uint64_t n = 1; n <= kBatches; ++n) {
        const std::size_t first = n % kQueues, second = 1 - first;
        title[n % kCells].store(n, std::memory_order_relaxed);
        hand_over(first, {false, n % kCells, n, 0, 0});
        if (n % 3 == 0) title[(n + 7) % kCells].store(n, std::memory_order_relaxed);  // for the second alone
        // The second queue waits for a Signal that is handed over only now, half of the time after the batch that waits.
        const Batch signal{true, 0, ++fence[first], 0, 0};
        const Batch batch{false, n % 3 == 0 ? (n + 7) % kCells : n % kCells, n, 0, fence[first]};
        if (n & 4) hand_over(first, signal);
        hand_over(second, batch);
        if (!(n & 4)) hand_over(first, signal);
        while (outstanding.load() > 12) std::this_thread::yield();  // so that writes and passes go on side by side
    }
    while (outstanding.load()) std::this_thread::yield();
    for (Worker& w : queues) {
        {
            std::lock_guard lock(w.mutex);
            w.closed = true;
        }
        w.work.notify_all();
    }
    for (std::thread& t : workers) t.join();
    for (Worker& w : queues) holds.detach(&w);
    check(passes.made() + passes.shared() == 2 * kBatches, "every batch made a pass or shared one");
    std::printf("%s: %llu batches had %llu passes\n", paced ? "passes kept apart" : "passes as they come",
                static_cast<unsigned long long>(2 * kBatches), static_cast<unsigned long long>(passes.made()));
}

void pace() {
    using leonida::PassPace;
    constexpr std::int64_t kUs = 1000;
    PassPace p;
    check(p.due(50'000 * kUs, 5) <= 50'000 * kUs, "the first pass waits for nothing");
    p.began();
    check(p.due(50'000 * kUs, 1) >= 50'000 * kUs, "one that runs is asked about again");
    p.ended(50'000 * kUs, 55'000 * kUs);
    check(p.average() == 5000 * kUs, "the first one's time is the average");
    check(p.due(55'100 * kUs, 0) == 55'100 * kUs, "nobody waits when the GPU has nothing to do");
    check(p.due(55'100 * kUs, 1) == 60'000 * kUs && p.due(55'100 * kUs, 2) == 65'000 * kUs && p.due(55'100 * kUs, 3) == 70'000 * kUs &&
              p.due(55'100 * kUs, 9) == 70'000 * kUs,
          "the rest after a pass");
    p.began();
    check(p.due(71'000 * kUs, 1) == 76'000 * kUs, "while one runs its rest is still to come");
    p.ended(70'000 * kUs, 78'000 * kUs);
    check(p.average() == 5375 * kUs, "the average follows");
    for (int i = 0; i < 200; ++i) p.began(), p.ended(0, 90'000 * kUs);
    check(p.due(0, 9) == 90'000 * kUs + 3 * PassPace::kMost, "no rest is longer than that of three batches");
    for (int i = 0; i < 200; ++i) p.began(), p.ended(89'900 * kUs, 90'000 * kUs);
    check(p.average() < 1000 * kUs && p.due(0, 1) == 90'000 * kUs + PassPace::kLeast, "short passes do not come closer for it");

    PassPace r(true);
    check(r.due(50'000 * kUs, 5) <= 50'000 * kUs + 3 * PassPace::kRestedLeast, "a rested start waits no longer than a rest");
    r.began(), r.ended(50'000 * kUs, 51'000 * kUs);
    check(r.due(51'000 * kUs, 0) == 51'000 * kUs + PassPace::kRestedIdle, "rested, an idle chip waits a moment too");
    check(r.due(51'000 * kUs, 1) == 51'000 * kUs + PassPace::kRestedLeast && r.due(51'000 * kUs, 9) == 51'000 * kUs + 3 * PassPace::kRestedLeast, "rested, the rest is longer");
}

}  // namespace

// Work wanted about twice a picture, asked for every `every` ms: how many rounds a second, and the longest time between two.
struct Rounds {
    double a_second = 0;
    std::int64_t longest = 0;
};
Rounds rounds(leonida::PicturePace& p, std::int64_t& now, std::uint64_t& shown, std::int64_t every, std::int64_t picture, std::int64_t seconds) {
    constexpr std::int64_t kMs = 1'000'000;
    const std::int64_t end = now + seconds * 1000 * kMs;
    std::int64_t last = now, next = now + picture;
    Rounds r;
    for (; now < end; now += every) {
        for (; picture && next <= now; next += picture) ++shown;
        if (!p.due(now, shown)) continue;
        r.a_second += 1.0 / double(seconds);
        r.longest = std::max(r.longest, now - last);
        last = now;
    }
    return r;
}
void picture_pace() {
    constexpr std::int64_t kMs = 1'000'000;
    leonida::PicturePace p;
    std::int64_t now = 1000 * kMs;
    std::uint64_t shown = 0;
    check(p.due(now, 0) && p.due(now + 1, 0), "before the first picture every round is due");
    Rounds r = rounds(p, now, shown, 16 * kMs, 0, 3);
    check(r.a_second > 60, "while nothing is shown (the game loads) every round is due");
    rounds(p, now, shown, 16 * kMs, 130 * kMs, 1);
    r = rounds(p, now, shown, 16 * kMs, 130 * kMs, 10);
    check(r.a_second > 15 && r.a_second < 20 && r.longest <= 66 * kMs, "130 ms a picture: 50 ms apart, as soon after as it is asked");
    rounds(p, now, shown, 16 * kMs, 60 * kMs, 1);
    r = rounds(p, now, shown, 16 * kMs, 60 * kMs, 10);
    check(r.a_second > 27 && r.a_second < 36 && r.longest <= 48 * kMs, "60 ms a picture: twice each");
    rounds(p, now, shown, 16 * kMs, 16 * kMs, 1);
    r = rounds(p, now, shown, 16 * kMs, 16 * kMs, 10);
    check(r.a_second > 60, "60 pictures a second: every round");
    rounds(p, now, shown, 16 * kMs, 5000 * kMs, 20);
    r = rounds(p, now, shown, 16 * kMs, 5000 * kMs, 20);
    check(r.longest <= 66 * kMs, "never longer apart than kMost");
}

int main() {
    pace();
    picture_pace();
    in_order();
    in_threads(false);
    in_threads(true);
    std::printf("queue_arrival_test: %ld checks, %ld failed\n", checks.load(), failed.load());
    return failed ? 1 : 0;
}
