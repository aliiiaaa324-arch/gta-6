// No command buffer is committed while the app is in the background: iOS fails such work, and a failed command buffer ends the title's device.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>

namespace gta6rt::metal {

class FrontGate {
public:
    static FrontGate& get() {
        static FrontGate* self = new FrontGate;
        return *self;
    }

    // Held around a commit. The constructor waits while the app is away.
    class Pass {
    public:
        explicit Pass(FrontGate& gate) : gate_(gate) {
            std::unique_lock lock(gate_.mutex_);
            gate_.changed_.wait(lock, [&] { return !gate_.away_; });
            ++gate_.passing_;
        }
        ~Pass() {
            std::lock_guard lock(gate_.mutex_);
            if (!--gate_.passing_) gate_.changed_.notify_all();
        }
        Pass(const Pass&) = delete;
        Pass& operator=(const Pass&) = delete;

    private:
        FrontGate& gate_;
    };

    // The app went to the background; returns once no commit is under way.
    void leave() {
        std::unique_lock lock(mutex_);
        away_ = true;
        changed_.wait(lock, [&] { return !passing_; });
    }
    void come_back() {
        std::lock_guard lock(mutex_);
        if (!away_) return;
        away_ = false;
        returns_.fetch_add(1, std::memory_order_release);
        changed_.notify_all();
    }
    bool away() {
        std::lock_guard lock(mutex_);
        return away_;
    }
    std::uint64_t returns() const { return returns_.load(std::memory_order_acquire); }  // times it came back

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool away_ = false;
    int passing_ = 0;
    std::atomic<std::uint64_t> returns_{0};
};

}  // namespace gta6rt::metal
