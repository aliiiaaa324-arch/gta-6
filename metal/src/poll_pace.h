// How long a thread that waits for a value the GPU writes into memory rests between two looks. Such a value comes about as long after it was
// asked for as the last ones did: seldom until shortly before, often from then on. A look every 50 us all the way was 20,000 a second on a
// phone, whose frames take hundreds of milliseconds.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>

namespace leonida {

class PollPace {
public:
    using us = std::chrono::microseconds;
    using ns = std::chrono::nanoseconds;
    PollPace(us often, us seldom) : often_(often), seldom_(seldom) {}

    us rest(ns waited) const {
        const ns near = *std::min_element(last_.begin(), last_.end()) * 3 / 4;
        return waited >= near ? often_ : std::clamp(std::chrono::duration_cast<us>(near - waited), often_, seldom_);
    }
    void came(ns waited) { last_[next_++ % last_.size()] = waited; }

private:
    us often_, seldom_;
    std::array<ns, 4> last_{};  // nothing known yet: often
    std::size_t next_ = 0;
};

}  // namespace leonida
