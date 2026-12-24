#pragma once

// The steady frame rate (the value "steady" of the app's frame rate limit): the highest rate the title keeps up with. The rate is held,
// not followed, so that every frame is shown equally long.
//
// A display shows a frame for a whole number of its refreshes, so the rates to choose from are refresh / n between 60 and 15 frames a
// second: 60, 40, 30, 24, 20, 17.1 and 15 at 120 Hz. For each frame the caller says how long after the last one it was presented and how
// much of that was spent waiting for its turn (frame_pacer.h, the display). The rest is what the frame needed: the title's own work, and
// the GPU's when the title had to wait for it.
//
//   * A rate that is held is given up when the title misses its turns, for one at which the last frames would have been in time. A frame
//     that is late by less than a turn is made up for by the ones after it; the display keeps the frame before it up meanwhile.
//   * A frame that needs longer than the slowest rate gives (a shader that is being made, a piece of the world that is being loaded) does
//     not count: no rate would show it in time.
//   * The next higher rate is tried when the frames would have been in time at it for a while. What it really takes shows only then (a
//     GPU that was done in time says nothing here): if it does not hold for the first seconds, the next try is twice as far away.
//   * Below 15 frames a second nothing is held: every frame is shown when it is ready.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace leonida {

class SteadyRate {
public:
    static constexpr double kFastest = 60.0, kStart = 30.0, kSlowest = 15.0;  // frames a second
    // Microseconds: how long a higher rate has to look possible, at first and at the most, and how long it then has to hold.
    static constexpr std::uint64_t kPatience = 4'000'000, kLongestPatience = 128'000'000, kTrial = 20'000'000;

    explicit SteadyRate(double refresh_hz = 60.0) { set_refresh(refresh_hz); }

    // The display's refreshes a second. The rate that is held stays the nearest one.
    void set_refresh(double hz) {
        if (!(hz >= kSlowest && hz <= kSlowest * kMost)) hz = 60.0;
        if (hz == hz_) return;
        const double held = n_ ? hz_ / n_ : kStart;
        hz_ = hz;
        fewest_ = std::max(1u, unsigned(std::ceil(hz / kFastest - 0.01)));
        most_ = std::max(fewest_, unsigned(std::floor(hz / kSlowest + 0.01)));
        patience_us_.fill(kPatience);
        raised_ = false;
        change_to(std::clamp(unsigned(std::lround(hz / held)), fewest_, most_));
    }
    double refresh_hz() const { return hz_; }

    std::uint32_t refreshes() const { return n_; }  // a frame is shown for
    std::uint32_t period_us() const { return std::uint32_t(std::lround(period(n_))); }
    double rate() const { return hz_ / n_; }

    // A frame was presented `interval_us` after the last one, `waited_us` of which it waited for its turn. True when the rate changed.
    bool frame(std::uint64_t interval_us, std::uint64_t waited_us) {
        const auto us = [](std::uint64_t v) { return double(std::min<std::uint64_t>(v, 10'000'000)); };
        frames_[count_++ % kWindow] = {us(interval_us), us(interval_us > waited_us ? interval_us - waited_us : 0)};
        const std::uint64_t passed = std::min<std::uint64_t>(interval_us, 250'000);  // a pause says nothing about the rate
        held_us_ += passed;
        calm_us_ += passed;
        if (raised_ && held_us_ >= kTrial) {
            raised_ = false;
            patience_us_[n_] = kPatience;
        }
        if (count_ < kFewest || count_ % 4) return false;

        if (!holds()) {
            calm_us_ = 0;
            if (n_ == most_) return false;
            if (raised_) patience_us_[n_] = std::min(patience_us_[n_] * 2, kLongestPatience);
            raised_ = false;
            // The last four alone too: when a heavier scene began just now, most of the others are from before it.
            change_to(std::max({n_ + 1, first_in_time(2 * kFewest, 0.98), first_in_time(4, 0.98)}));
            return true;
        }
        if (n_ == fewest_ || first_in_time(kWindow, 0.85) >= n_) calm_us_ = 0;
        if (calm_us_ < patience_us_[n_ - (n_ > fewest_)]) return false;
        change_to(n_ - 1);
        raised_ = true;
        return true;
    }

private:
    static constexpr unsigned kMost = 32;                      // refreshes a frame
    static constexpr std::size_t kWindow = 128, kFewest = 16;  // frames
    struct Frame {
        double interval, need;  // microseconds
    };

    double period(unsigned n) const { return 1e6 * n / hz_; }
    static bool few(double missed, std::size_t of) { return missed <= std::max(1.0, double(of) / 32); }

    void change_to(unsigned n) {
        n_ = n;
        count_ = 0;
        held_us_ = calm_us_ = 0;
    }

    // Calls f for the last `frames` frames since the rate changed, without those no rate would show in time. How many those were.
    template <typename F>
    std::size_t each_of_last(std::size_t frames, F&& f) const {
        const std::size_t n = std::min({frames, count_, kWindow});
        std::size_t left_out = 0;
        for (std::size_t i = count_ - n; i < count_; ++i) {
            const Frame& frame = frames_[i % kWindow];
            if (frame.need > period(most_)) ++left_out;
            else f(frame);
        }
        return left_out;
    }

    // Whether the title has kept its turns at the rate it is held at.
    bool holds() const {
        double sum = 0;
        std::size_t kept = 0;
        const std::size_t left_out = each_of_last(2 * kFewest, [&](const Frame& f) { sum += f.interval, ++kept; });
        return left_out < kept && few(sum / period(n_) - double(kept), kept);
    }

    // The fewest refreshes at which the last `frames` frames would have been in time and would have filled no more than `full` of it.
    unsigned first_in_time(std::size_t frames, double full) const {
        for (unsigned n = fewest_; n < most_; ++n) {
            const double p = period(n);
            double late = 0, sum = 0;
            std::size_t kept = 0, missed = 0;
            const std::size_t left_out = each_of_last(frames, [&](const Frame& f) {
                ++kept;
                sum += f.need;
                late = std::max(0.0, late + f.need - p);
                if (late > p / 2) ++missed;
                if (late >= p) late = std::fmod(late, p);  // the turn is gone, the pacer goes on with the next
            });
            if (left_out < kept && sum <= full * p * double(kept) && few(double(missed), kept)) return n;
        }
        return most_;
    }

    double hz_ = 0;
    unsigned n_ = 0, fewest_ = 1, most_ = 1;
    std::array<Frame, kWindow> frames_{};
    std::size_t count_ = 0;                                // of frames since the rate changed
    std::uint64_t held_us_ = 0;                            // since then
    std::uint64_t calm_us_ = 0;                            // since when the next higher rate looks possible
    std::array<std::uint64_t, kMost + 1> patience_us_{};   // by refreshes
    bool raised_ = false;                                  // to a rate that is still on trial
};

}  // namespace leonida
