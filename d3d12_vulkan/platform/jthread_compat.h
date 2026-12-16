#pragma once

// std::jthread / std::stop_token for toolchains whose libc++ still hides them behind -fexperimental-library (Apple's
// libc++ up to the one in Xcode 16.4). Where the library has them (`__cpp_lib_jthread`), these are the std types.
// The fallback keeps the part of the interface the backend uses: construction from a callable that takes a
// stop_token (or none), request_stop(), joinable(), join(), move assignment that stops and joins the old thread,
// and a destructor that does the same. It does not provide stop_callback or condition_variable_any::wait with a token.
#include <version>

#include <chrono>

#if defined(__cpp_lib_jthread) && !defined(GTA6RT_JTHREAD_FORCE_COMPAT)
#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <thread>
namespace rthost {
using jthread = std::jthread;
using stop_token = std::stop_token;
// Sleeps up to `d` and returns early when stop is requested; true when it was.
template <class Rep, class Period>
bool sleep_or_stop(const stop_token& stop, std::chrono::duration<Rep, Period> d) {
    std::mutex m;
    std::condition_variable_any cv;
    std::unique_lock lock(m);
    cv.wait_for(lock, stop, d, [] { return false; });
    return stop.stop_requested();
}
}  // namespace rthost
#else
#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
namespace rthost {

class stop_token {
public:
    stop_token() noexcept = default;
    explicit stop_token(std::shared_ptr<std::atomic<bool>> state) noexcept : state_(std::move(state)) {}
    bool stop_requested() const noexcept { return state_ && state_->load(std::memory_order_acquire); }
    bool stop_possible() const noexcept { return state_ != nullptr; }

private:
    std::shared_ptr<std::atomic<bool>> state_;
};

class jthread {
public:
    jthread() noexcept = default;

    template <class F, class... Args,
              class = std::enable_if_t<!std::is_same_v<std::remove_cv_t<std::remove_reference_t<F>>, jthread>>>
    explicit jthread(F&& f, Args&&... args)
        : stop_(std::make_shared<std::atomic<bool>>(false)),
          thread_(&jthread::run<std::decay_t<F>, std::decay_t<Args>...>, stop_token(stop_), std::forward<F>(f),
                  std::forward<Args>(args)...) {}

    jthread(const jthread&) = delete;
    jthread& operator=(const jthread&) = delete;
    jthread(jthread&& other) noexcept = default;
    jthread& operator=(jthread&& other) noexcept {
        if (this != &other) {
            finish();
            stop_ = std::move(other.stop_);
            thread_ = std::move(other.thread_);
        }
        return *this;
    }
    ~jthread() { finish(); }

    bool joinable() const noexcept { return thread_.joinable(); }
    void join() { thread_.join(); }
    void detach() { thread_.detach(); }
    bool request_stop() noexcept { return stop_ && !stop_->exchange(true, std::memory_order_acq_rel); }
    stop_token get_stop_token() const noexcept { return stop_token(stop_); }
    std::thread::id get_id() const noexcept { return thread_.get_id(); }

private:
    template <class F, class... Args>
    static void run(stop_token token, F f, Args... args) {
        if constexpr (std::is_invocable_v<F, stop_token, Args...>) f(token, std::move(args)...);
        else f(std::move(args)...);
    }
    void finish() noexcept {
        if (thread_.joinable()) {
            request_stop();
            thread_.join();
        }
    }
    std::shared_ptr<std::atomic<bool>> stop_;
    std::thread thread_;
};

// Sleeps up to `d` and returns early when stop is requested; true when it was. Without condition_variable_any's token
// overload it polls in 20 ms steps, which is all a once-a-second watcher needs.
template <class Rep, class Period>
bool sleep_or_stop(const stop_token& stop, std::chrono::duration<Rep, Period> d) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(d);
    while (!stop.stop_requested()) {
        const auto left = end - std::chrono::steady_clock::now();
        if (left <= std::chrono::steady_clock::duration::zero()) break;
        std::this_thread::sleep_for(std::min<std::chrono::steady_clock::duration>(left, std::chrono::milliseconds(20)));
    }
    return stop.stop_requested();
}

}  // namespace rthost
#endif
