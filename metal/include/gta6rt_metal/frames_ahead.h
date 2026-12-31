// The pictures the title has presented whose work the GPU has not finished. Held to a few ("Button response" in the app), the title's wait
// for its next frame's turn lasts until there are fewer: the frame it makes then does not wait behind older ones, and what was pressed is
// seen sooner. Frames can be fewer, because the processor and the GPU then work side by side less. Plain C++:
// metal/tests/frames_ahead_test.cpp.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>

namespace gta6rt::gpu {

class FramesAhead {
    struct State {
        std::mutex mutex;
        std::condition_variable fewer;
        std::uint32_t unfinished = 0;
    };

public:
    static constexpr int kGiveUps = 8;  // waits that ran out in a row: something else holds the GPU's work, and waiting only adds to it

    // One presented picture. done() when the GPU has finished with it; going away unfinished (a picture that was dropped) does the same.
    class Frame {
    public:
        Frame(std::shared_ptr<State> state, double began) : began(began), state_(std::move(state)) {
            std::lock_guard lock(state_->mutex);
            ++state_->unfinished;
        }
        ~Frame() { done(); }
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;
        void done() {
            if (done_.exchange(true)) return;
            {
                std::lock_guard lock(state_->mutex);
                --state_->unfinished;
            }
            state_->fewer.notify_all();
        }
        const double began;  // when the title began to make it, seconds; 0: not known

    private:
        std::shared_ptr<State> state_;
        std::atomic<bool> done_{false};
    };

    std::shared_ptr<Frame> present(double began = 0) { return std::make_shared<Frame>(state_, began); }

    // Until fewer than `most` pictures are unfinished, for at most `longest`; false when that ran out. One thread asks at a time.
    bool wait_below(std::uint32_t most, std::chrono::milliseconds longest) {
        if (!most || gave_up()) return true;
        std::unique_lock lock(state_->mutex);
        if (state_->fewer.wait_for(lock, longest, [&] { return state_->unfinished < most; })) {
            ran_out_ = 0;
            return true;
        }
        ++ran_out_;
        return false;
    }
    bool gave_up() const { return ran_out_.load() >= kGiveUps; }
    std::uint32_t unfinished() const {
        std::lock_guard lock(state_->mutex);
        return state_->unfinished;
    }

private:
    std::shared_ptr<State> state_ = std::make_shared<State>();  // the pictures keep it: they can outlive this
    std::atomic<int> ran_out_{0};
};

}  // namespace gta6rt::gpu
