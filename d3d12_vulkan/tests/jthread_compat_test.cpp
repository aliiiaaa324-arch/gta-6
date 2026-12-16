// rthost::jthread / stop_token / sleep_or_stop (platform/jthread_compat.h): the std types where the library has them,
// the fallback where it does not. Built both ways (-DGTA6RT_JTHREAD_FORCE_COMPAT=1 selects the fallback anywhere).
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "../platform/jthread_compat.h"

namespace {
int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                           \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(c)) {                                                                        \
            ++g_failed;                                                                    \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c);                       \
        }                                                                                  \
    } while (0)

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

void wait_true(const std::atomic<bool>& f, int max_ms = 2000) {
    const auto t = Clock::now();
    while (!f.load() && ms_since(t) < max_ms) std::this_thread::sleep_for(milliseconds(1));
}
}  // namespace

int main() {
    // stop_token callable: runs until stop is requested, the destructor requests it and joins.
    {
        std::atomic<bool> started{false}, ended{false};
        const auto t = Clock::now();
        {
            rthost::jthread th([&](rthost::stop_token st) {
                started = true;
                while (!st.stop_requested()) std::this_thread::sleep_for(milliseconds(1));
                ended = true;
            });
            wait_true(started);
            CHECK(started.load());
            CHECK(!ended.load());
            CHECK(th.joinable());
        }
        CHECK(ended.load());      // the destructor stopped and joined it
        CHECK(ms_since(t) < 1500);
    }
    // callable without a token, with arguments.
    {
        std::atomic<int> sum{0};
        {
            rthost::jthread th([&sum](int a, int b) { sum = a + b; }, 40, 2);
        }
        CHECK(sum.load() == 42);
    }
    // move assignment stops and joins the previous thread; `= {}` does the same.
    {
        std::atomic<bool> first_ended{false}, second_ended{false};
        rthost::jthread a([&](rthost::stop_token st) {
            while (!st.stop_requested()) std::this_thread::sleep_for(milliseconds(1));
            first_ended = true;
        });
        a = rthost::jthread([&](rthost::stop_token st) {
            while (!st.stop_requested()) std::this_thread::sleep_for(milliseconds(1));
            second_ended = true;
        });
        CHECK(first_ended.load());
        CHECK(!second_ended.load());
        CHECK(a.joinable());
        a = {};
        CHECK(second_ended.load());
        CHECK(!a.joinable());
    }
    // request_stop: true the first time, false after; the token sees it; manual join.
    {
        std::atomic<bool> ended{false};
        rthost::jthread th([&](rthost::stop_token st) {
            while (!st.stop_requested()) std::this_thread::sleep_for(milliseconds(1));
            ended = true;
        });
        auto tok = th.get_stop_token();
        CHECK(tok.stop_possible());
        CHECK(!tok.stop_requested());
        CHECK(th.request_stop());
        CHECK(!th.request_stop());
        CHECK(tok.stop_requested());
        th.join();
        CHECK(ended.load());
        CHECK(!th.joinable());
    }
    // a default token can never stop.
    {
        rthost::stop_token none;
        CHECK(!none.stop_possible());
        CHECK(!none.stop_requested());
    }
    // sleep_or_stop: full wait without a stop, early return with one.
    {
        std::atomic<bool> go{false};
        rthost::jthread th([&](rthost::stop_token st) {
            go = true;
            const auto t = Clock::now();
            const bool stopped = rthost::sleep_or_stop(st, std::chrono::seconds(5));
            CHECK(stopped);
            CHECK(ms_since(t) < 2000);
        });
        wait_true(go);
        std::this_thread::sleep_for(milliseconds(50));
        th.request_stop();
        th.join();

        std::atomic<bool> quiet{false};
        rthost::jthread th2([&](rthost::stop_token st) {
            const auto t = Clock::now();
            const bool stopped = rthost::sleep_or_stop(st, milliseconds(120));
            CHECK(!stopped);
            CHECK(ms_since(t) >= 110);
            quiet = true;
        });
        wait_true(quiet);
        CHECK(quiet.load());
    }
#if defined(__cpp_lib_jthread) && !defined(GTA6RT_JTHREAD_FORCE_COMPAT)
    std::printf("variant: std::jthread\n");
#else
    std::printf("variant: fallback\n");
#endif
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
