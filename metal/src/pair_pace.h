// A picture made between two of the title's own: how long each of the two stays up. The made one is shown as soon as the later of its two
// neighbours is ready, and that one half its time after it, so the title's own pictures come half a frame later than they would.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace leonida {

class PairPace {
public:
    static constexpr double kLongest = 0.5;  // seconds between two of the title's: what moved in more is not the same movement any more

    // One of the title's pictures was ready at `end` (seconds); `refresh`: seconds between two of the display's. Returns the least time in
    // seconds that a picture stays up; 0: nothing is to be made between this one and the one before.
    double next(double end, double refresh) {
        const double took = end - end_;
        const bool first = end_ <= 0;
        end_ = end;
        if (first || took <= 0 || took > kLongest) {
            count_ = 0, typical_ = 0;
            return 0;
        }
        last_[count_++ % last_.size()] = took;
        if (count_ < 3) return 0;
        const std::size_t n = std::min(count_, last_.size());
        std::array<double, 8> sorted = last_;
        std::nth_element(sorted.begin(), sorted.begin() + n / 2, sorted.begin() + n);
        double sum = 0;
        std::size_t kept = 0;
        for (std::size_t i = 0; i < n; ++i)
            if (last_[i] < 1.8 * sorted[n / 2]) sum += last_[i], ++kept;  // one for which a shader was made says nothing about the next
        typical_ = sum / double(kept);
        // Rounded down, so that pictures never queue up, and a quarter of a refresh off, so that which refresh it is does not hang on rounding.
        const double steps = std::floor(0.97 * typical_ / 2 / refresh + 0.1);
        return steps < 1 ? 0 : (steps - 0.25) * refresh;
    }

    // The seconds between two of the title's pictures as next() takes them; 0: not known yet.
    double typical() const { return typical_; }

private:
    std::array<double, 8> last_{};
    std::size_t count_ = 0;
    double end_ = 0, typical_ = 0;
};

// Whether a picture is made at all: not while the title makes fewer than `floor` a second, where the made ones answer late and their
// guesses show, with a margin before they come back so that it does not switch to and fro; 0: always.
class PairFloor {
public:
    static constexpr double kBack = 1.15;

    bool allows(double seconds_a_picture, double floor) {
        if (floor <= 0) return on_ = true;
        if (seconds_a_picture <= 0) return on_;
        const double rate = 1 / seconds_a_picture;
        if (on_ && rate < floor) on_ = false;
        else if (!on_ && rate >= floor * kBack) on_ = true;
        return on_;
    }

private:
    bool on_ = true;
};

}  // namespace leonida
