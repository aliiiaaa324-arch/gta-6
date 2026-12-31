// Host test of src/pair_queue.h with its three sides: the title, the GPU that finishes pictures, and the thread that shows them.
#include "../src/pair_queue.h"

#include <atomic>
#include <cstdio>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Picture { int number = 0; };
using Queue = leonida::PairQueue<Picture, 4>;

struct Later {  // the GPU: does things in order, a little later
    std::mutex m; std::condition_variable cv; std::deque<std::pair<Picture*, bool>> todo; bool stop = false; Queue& q; std::thread t;
    explicit Later(Queue& queue) : q(queue), t([this] { run(); }) {}
    void add(Picture* p, bool ready) { std::lock_guard l(m); todo.push_back({p, ready}); cv.notify_all(); }
    void run() {
        for (;;) {
            std::unique_lock l(m);
            cv.wait(l, [&] { return stop || !todo.empty(); });
            if (todo.empty()) return;
            const auto [p, ready] = todo.front(); todo.pop_front(); l.unlock();
            std::this_thread::sleep_for(100us);
            ready ? q.ready(p) : q.give_back(p);
        }
    }
    ~Later() { { std::lock_guard l(m); stop = true; cv.notify_all(); } t.join(); }
};

int main() {
    Queue q;
    std::vector<int> shown;
    std::atomic<int> pairs{0};
    {
        Later gpu(q);
        std::thread show([&] {
            Picture *p = nullptr, *before = nullptr;
            while (q.next(p)) {
                if (!p) { if (before) q.give_back(std::exchange(before, nullptr)); continue; }
                if (before) pairs += before->number + 1 == p->number;
                shown.push_back(p->number);
                if (before) gpu.add(before, false);
                before = p;
            }
        });
        for (int i = 0; i < 2000; ++i) {
            Picture* p = q.room(2000ms);
            CHECK(p);
            if (!p) break;
            p->number = i;
            gpu.add(p, true);
            if (i % 500 == 499) CHECK(q.drain(2000ms));  // frame generation is switched off, and on again
        }
        CHECK(q.drain(2000ms));
        q.stop();
        show.join();
    }
    CHECK(shown.size() == 2000);
    for (std::size_t i = 0; i < shown.size(); ++i) if (shown[i] != int(i)) { CHECK(!"in order"); break; }
    CHECK(pairs <= 1996 && pairs >= 1996 - 4 * 4);  // all but the first of each stretch, and what was under way at its end

    Queue full;
    for (int i = 0; i < 4; ++i) CHECK(full.room(10ms));
    CHECK(!full.room(10ms) && !full.drain(50ms));  // nobody shows them: no wait without an end
    std::printf("pair_queue_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
