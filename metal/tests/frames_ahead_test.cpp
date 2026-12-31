// Host test of include/gta6rt_metal/frames_ahead.h: the title's wait for fewer unfinished pictures, with a GPU on a thread of its own.
#include "../include/gta6rt_metal/frames_ahead.h"

#include <chrono>
#include <cstdio>
#include <deque>
#include <thread>
#include <vector>

using gta6rt::gpu::FramesAhead;
using namespace std::chrono_literals;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    using clock = std::chrono::steady_clock;
    {  // counted from present to done(), or to the end of a picture that was dropped; done() twice counts once
        FramesAhead a;
        auto one = a.present(1.5), two = a.present();
        CHECK(a.unfinished() == 2 && one->began == 1.5 && two->began == 0);
        one->done();
        one->done();
        CHECK(a.unfinished() == 1);
        two.reset();
        CHECK(a.unfinished() == 0);
        one.reset();
        CHECK(a.unfinished() == 0);
    }
    {  // nothing to wait for, and no limit
        FramesAhead a;
        CHECK(a.wait_below(1, 0ms));
        auto f = a.present();
        CHECK(a.wait_below(0, 0ms));
        CHECK(a.wait_below(2, 0ms));
        CHECK(!a.wait_below(1, 1ms));
    }
    {  // the wait ends when the GPU finishes, not before
        FramesAhead a;
        auto f = a.present();
        const auto t0 = clock::now();
        std::thread gpu([&] {
            std::this_thread::sleep_for(30ms);
            f->done();
        });
        CHECK(a.wait_below(1, 2000ms));
        const auto waited = clock::now() - t0;
        CHECK(waited >= 30ms && waited < 1000ms);
        gpu.join();
    }
    {  // a title that presents as fast as it can and a GPU that takes a while: never more than `most` unfinished after a wait
        for (const std::uint32_t most : {1u, 2u}) {
            FramesAhead a;
            std::mutex m;
            std::condition_variable work;
            std::deque<std::shared_ptr<FramesAhead::Frame>> queue;
            bool stop = false;
            std::thread gpu([&] {
                for (;;) {
                    std::unique_lock lock(m);
                    work.wait(lock, [&] { return stop || !queue.empty(); });
                    if (queue.empty()) return;
                    auto f = queue.front();
                    queue.pop_front();
                    lock.unlock();
                    std::this_thread::sleep_for(3ms);
                    f->done();
                }
            });
            std::uint32_t most_seen = 0;
            for (int i = 0; i < 40; ++i) {
                CHECK(a.wait_below(most, 2000ms));
                most_seen = std::max(most_seen, a.unfinished());
                std::lock_guard lock(m);
                queue.push_back(a.present());
                work.notify_one();
            }
            {
                std::lock_guard lock(m);
                stop = true;
            }
            work.notify_one();
            gpu.join();
            CHECK(most_seen == most - 1);
            CHECK(a.unfinished() == 0 && !a.gave_up());
        }
    }
    {  // a GPU whose work is held by something else: after a few waits that run out in a row it is left alone
        FramesAhead a;
        auto held = a.present();
        for (int i = 0; i < FramesAhead::kGiveUps; ++i) CHECK(!a.wait_below(1, 1ms));
        CHECK(a.gave_up());
        const auto t0 = clock::now();
        CHECK(a.wait_below(1, 1000ms));
        CHECK(clock::now() - t0 < 500ms);
    }
    {  // one that runs out now and then is not given up on
        FramesAhead a;
        for (int i = 0; i < 3 * FramesAhead::kGiveUps; ++i) {
            auto f = a.present();
            if (i % 2) CHECK(!a.wait_below(1, 1ms));
            f->done();
            CHECK(a.wait_below(1, 1ms));
        }
        CHECK(!a.gave_up());
    }
    {  // pictures outlive the counter (the GPU finishes one after the presenter is gone)
        std::shared_ptr<FramesAhead::Frame> f;
        {
            FramesAhead a;
            f = a.present();
        }
        f->done();
        CHECK(true);
    }
    std::printf("frames_ahead_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
