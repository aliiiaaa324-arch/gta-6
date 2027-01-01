// How late this machine ends a plain wait, without the engine: idle, and beside one busy thread.
#include <mach/mach_time.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>
using C = std::chrono::steady_clock;
template <typename F> void run(const char* what, F wait) {
    double sum = 0, most = 0;
    const int n = 100;
    for (int i = 0; i < n; ++i) {
        const auto until = C::now() + std::chrono::milliseconds(50);
        wait(until);
        const double late = std::chrono::duration<double, std::milli>(C::now() - until).count();
        sum += late, most = std::max(most, late);
    }
    std::printf("plain wait, %s: %.2f ms late, %.2f at most\n", what, sum / n, most);
    std::fflush(stdout);
}
int main() {
    std::mutex m; std::condition_variable cv; std::unique_lock l(m);
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    const auto cond = [&](C::time_point t) { while (cv.wait_until(l, t) != std::cv_status::timeout) {} };
    const auto mach = [&](C::time_point t) { const double ns = std::chrono::duration<double, std::nano>(t - C::now()).count(); mach_wait_until(mach_absolute_time() + std::uint64_t(ns * tb.denom / tb.numer)); };
    run("condition variable, idle", cond);
    run("mach_wait_until, idle", mach);
    std::atomic<bool> stop{false};
    std::thread busy([&] { while (!stop) {} });
    run("condition variable, one busy thread", cond);
    run("mach_wait_until, one busy thread", mach);
    stop = true; busy.join();
}
