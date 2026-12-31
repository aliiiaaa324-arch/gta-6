#pragma once

// How much lighter a scene is drawn while the phone is hot, before iOS slows it down much more.
// Plain C++: ios/App/tests/heat_rule_test.cpp.

namespace via::app {

class HeatRule {
public:
    static constexpr double kPatience = 60;  // seconds under "serious" before a step is given back

    // `heat` is ProcessInfo.thermalState, 0 to 3; `now` in seconds. The least number of steps (host/src/title_fixes.h).
    int step(int heat, double now) {
        const int least = heat >= 3 ? 3 : heat == 2 ? 2 : 0;
        if (least >= step_) {
            step_ = least;
            since_ = now;
        } else if (now - since_ >= kPatience) {
            --step_;
            since_ = now;
        }
        return step_;
    }

private:
    int step_ = 0;
    double since_ = 0;
};

}  // namespace via::app
