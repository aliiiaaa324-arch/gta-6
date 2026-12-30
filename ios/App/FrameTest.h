#pragma once

// The numbers of the frame test (UI/FrameTestScreen.mm): what the engine made of our own scene on this phone. That scene (tools/ios/test_title,
// scene=load) has about as many commands in a picture as the game and hardly any light, so its rate tells what the engine and the processor
// leave room for. The game stays below it.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "PerfMeter.h"

namespace via::app {

struct FrameTestResult {
    int frames = 0;
    double seconds = 0;  // that they took
    double fps = 0, low1 = 0, longest_ms = 0;
    double gpu = -1, cpu = -1, thread = -1;  // 0 to 1; below 0: not known
    double draws = 0;                        // of a frame
    std::uint64_t memory = 0;                // the most the app held
};

class FrameTest {
public:
    static constexpr double kWarmUp = 5, kMeasured = 30;  // seconds of frames; the first ones wait for their pipelines
    struct Reading {
        PerfReading of;
        std::uint64_t draws = 0;  // counts up from the start
        std::uint64_t memory = 0;
        bool away = false;        // the app was not in front all the time since the last reading, whose frames do not count then
    };
    void add(const Reading& r);
    double left() const;  // seconds of frames until the end
    bool done() const { return left() <= 0; }
    FrameTestResult result() const;

private:
    Reading before_;
    bool begun_ = false;
    double warm_ = 0, measured_ = 0;
    std::vector<float> frames_;
    double seconds_ = 0, gpu_s_ = 0, cpu_s_ = 0, thread_s_ = 0, draws_ = 0, drawn_ = 0;  // of the readings that lie in the measured time
    std::uint64_t memory_ = 0;
};

std::string line_of(const FrameTestResult& r);  // "87 FPS, slowest 1% 61 FPS, longest frame 23 ms"
std::string limit_of(const FrameTestResult& r);  // what kept it from being faster
std::vector<std::pair<std::string, std::string>> rows_of(const FrameTestResult& r);

}  // namespace via::app
