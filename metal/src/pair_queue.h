// The title's pictures on their way to the thread that shows them with one made before each (MetalSwapchain::Pairs). A picture is held
// until the one after it is shown, because the picture between the two is made of both.
#pragma once

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>

namespace leonida {

template <class Picture, std::size_t kRoom> class PairQueue {
public:
    // Room for the next picture; null when none came free in time.
    Picture* room(std::chrono::milliseconds longest) {
        std::unique_lock lock(mutex_);
        Slot* free = nullptr;
        cv_.wait_for(lock, longest, [&] {
            for (Slot& s : slots_)
                if (!s.taken) return free = &s, true;
            return false;
        });
        if (!free) return nullptr;
        free->taken = true, ++open_;
        return &free->picture;
    }
    void ready(Picture* p) {
        std::lock_guard lock(mutex_);
        ready_.push_back(p);
        cv_.notify_all();
    }
    void give_back(Picture* p) {
        std::lock_guard lock(mutex_);
        for (Slot& s : slots_)
            if (&s.picture == p && s.taken) s.taken = false, --open_;
        cv_.notify_all();
    }

    // The showing thread: false at the end. A null picture asks it to give back the one it holds.
    bool next(Picture*& p) {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [&] { return stop_ || forget_ || !ready_.empty(); });
        if (stop_) return false;
        p = nullptr;
        if (ready_.empty()) forget_ = false;
        else p = ready_.front(), ready_.pop_front();
        return true;
    }

    // Until every picture is shown and given back; false when that took too long.
    bool drain(std::chrono::milliseconds longest) {
        std::unique_lock lock(mutex_);
        if (!open_) return true;
        const auto end = std::chrono::steady_clock::now() + longest;
        do {  // a picture that was still being drawn comes after the first asking
            forget_ = true;
            cv_.notify_all();
            cv_.wait_for(lock, std::chrono::milliseconds(20), [&] { return !open_ || stop_; });
        } while (open_ && !stop_ && std::chrono::steady_clock::now() < end);
        forget_ = false;
        return !open_;
    }
    void stop() {
        std::lock_guard lock(mutex_);
        stop_ = true;
        cv_.notify_all();
    }

private:
    struct Slot {
        Picture picture{};
        bool taken = false;
    };
    std::mutex mutex_;
    std::condition_variable cv_;
    std::array<Slot, kRoom> slots_;
    std::deque<Picture*> ready_;
    std::size_t open_ = 0;
    bool stop_ = false, forget_ = false;
};

}  // namespace leonida
