// Pictures that come slower than the slowest rate the title is held at (d3d12_vulkan/src/steady_rate.h) are shown evenly. Each takes another
// time to be made, 300 ms, then 350, then 280; shown the moment it is ready it stands on the display for just as uneven a time, and that is
// what is seen as a jerk. So a picture stays up for as long as the last ones took on average, and the one after it, which is ready by then
// as often as not, waits for its turn. The title goes on meanwhile: no picture is lost by it, each is seen a little later. That wait grows
// when a picture is late, by as much as it was, and is brought back when the last pictures would have been in time with less of it.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <mutex>

namespace leonida {

class EvenPictures {
public:
    static constexpr double kFastest = 15.0, kSlowest = 1.25;  // pictures a second

    // Seconds the picture before the next one is to stay up at least; 0: as short as it likes. `refresh`: seconds between two of the display's.
    double hold(double refresh) const {
        std::lock_guard lock(mutex_);
        if (count_ < 4) return 0;
        const std::size_t n = std::min(count_, last_.size());
        std::array<double, kWindow> took;
        double spare = 1e9, sum = 0;
        for (std::size_t i = 0; i < n; ++i) {
            took[i] = last_[i].took;
            spare = std::min(spare, last_[i].spare);
        }
        std::nth_element(took.begin(), took.begin() + n / 2, took.begin() + n);
        const double usual = took[n / 2];
        std::size_t kept = 0;
        for (std::size_t i = 0; i < n; ++i)
            if (took[i] < 1.8 * usual) sum += took[i], ++kept;  // one for which a shader was made says nothing about the next
        const double mean = sum / double(kept);
        if (mean < 1 / kFastest || mean > 1 / kSlowest) return 0;
        const double held = mean - std::clamp((spare - refresh) / 4, mean / 200, mean / 4);
        return (std::round(held / refresh) - 0.25) * refresh;  // which refresh that is does not hang on rounding
    }

    // A picture for which hold() was `held` was made at `ready` and shown at `shown` (seconds of one clock).
    void shown(double held, double ready, double shown) {
        std::lock_guard lock(mutex_);
        if (ready <= 0 || shown < ready || (shown_ > 0 && (shown <= shown_ || ready <= ready_ || ready - ready_ > 2))) {  // not shown, or a pause
            count_ = 0;
            ready_ = shown_ = 0;
            return;
        }
        way_ = std::min(way_ * 1.01 + 1e-5, shown - ready);
        if (shown_ > 0) last_[count_++ % kWindow] = {ready - ready_, held > 0 ? shown_ + held - ready - way_ : 0};
        ready_ = ready;
        shown_ = shown;
    }

private:
    static constexpr std::size_t kWindow = 8;
    struct Picture {
        double took;   // seconds after the one before
        double spare;  // it waited for its turn; negative: it was late
    };
    mutable std::mutex mutex_;
    std::array<Picture, kWindow> last_{};
    std::size_t count_ = 0;
    double ready_ = 0, shown_ = 0;
    double way_ = 0.05;  // from the GPU's end to the display, when nothing holds a picture
};

}  // namespace leonida
