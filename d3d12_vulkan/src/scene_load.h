#pragma once

// How much lighter than chosen the title's scene is to be drawn, in steps, so that a heavy place costs detail far away and not frames. The
// host turns a step into numbers of the title's own (host/src/title_graphics.cpp); here is only when one is taken:
//
//   * When the last frames needed longer than 30 a second allow, the scene gets a step lighter, and all of them at once when they needed
//     twice as long.
//   * When they have needed far less for a while, it gets a step back. What that really takes shows only then: if it does not hold, the next
//     try is twice as far away.
//
// What a frame needed is the time since the one before without the waits for its turn, as steady_rate.h has it.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace leonida {

class SceneLoad {
public:
    static constexpr int kSteps = 3;
    static constexpr std::uint64_t kAllowed = 33'333, kRoomFor = 22'000;                        // microseconds a frame
    static constexpr std::uint64_t kPatience = 6'000'000, kLongestPatience = 192'000'000, kTrial = 15'000'000;

    int step() const { return step_; }

    // A frame came `interval_us` after the last one and waited `waited_us` of that for its turn. True when the step changed.
    bool frame(std::uint64_t interval_us, std::uint64_t waited_us) {
        if (interval_us > 2'000'000) {  // a pause, or something being loaded
            count_ = 0;
            return false;
        }
        since_ += interval_us;
        if (settle_ && settle_--) return false;  // the frames under way when the step changed
        needs_[count_++ % kWindow] = interval_us - std::min(interval_us, waited_us);
        if (count_ < kWindow) return false;
        std::array<std::uint64_t, kWindow> sorted = needs_;
        std::nth_element(sorted.begin(), sorted.begin() + kWindow / 2, sorted.end());
        const std::uint64_t need = sorted[kWindow / 2];

        if (back_ && since_ >= kTrial) {
            patience_[step_] = kPatience;
            back_ = false;
        }
        if (need > kAllowed && step_ < kSteps) {
            if (back_) patience_[step_] = std::min(patience_[step_] * 2, kLongestPatience);
            back_ = false;
            return go(need > 2 * kAllowed ? kSteps : step_ + 1);
        }
        if (need > kRoomFor) room_since_ = since_;
        if (!step_ || since_ - room_since_ < patience_[step_ - 1]) return false;
        back_ = true;
        return go(step_ - 1);
    }

private:
    static constexpr std::size_t kWindow = 7;

    bool go(int step) {
        step_ = step;
        count_ = 0;
        settle_ = 3;
        since_ = room_since_ = 0;
        return true;
    }

    int step_ = 0;
    bool back_ = false;  // at a step that is still on trial
    int settle_ = 0;
    std::array<std::uint64_t, kWindow> needs_{};
    std::size_t count_ = 0;
    std::uint64_t since_ = 0, room_since_ = 0;  // microseconds since the step changed, and at which of them there was no room last
    std::array<std::uint64_t, kSteps> patience_ = {kPatience, kPatience, kPatience};  // before a step is tried again, by step
};

}  // namespace leonida
