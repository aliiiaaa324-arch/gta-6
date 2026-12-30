#pragma once

// After a run that ended badly the next one starts with other settings that go against its cause, a step more each time it happens again.
// They lie over the person's own, which stay as they are, until the person takes them back.
//
// Plain C++, no Foundation: tests/recovery_test.cpp runs on Linux and macOS.

#include <string>
#include <utility>
#include <vector>

#include "RunLog.h"

namespace via::app {

using Changes = std::vector<std::pair<std::string, std::string>>;  // option key, value

// The steps taken so far, a digit for each cause: "m1c2". What is not of this form counts as none.
struct Steps {
    int memory = 0, gpu = 0, stood_still = 0, crash = 0;
};
Steps steps_of(const std::string& text);
std::string text_of(const Steps& s);  // "" for none

// The steps after a run that ended for `cause`. The same as before when nothing is known to help, or no step is left.
Steps after(Steps s, RunEnd::Cause cause);

Changes changes_of(const Steps& s);
// The same in words: "Streaming memory 1.75 GiB, Processor memory order Full".
std::string words_of(const Changes& c);

}  // namespace via::app
