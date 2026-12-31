#pragma once

// The numbers of the performance panel over the game, from what the engine and the phone count.

#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace via::app {

struct PerfReading {
    double at = 0;                 // seconds
    std::vector<float> frames;     // milliseconds of each frame shown since the last reading, oldest first
    std::uint64_t made = 0;        // pictures made between two frames, and the rest: counted up from the start
    std::uint64_t gpu_ns = 0;
    double cpu_s = 0;              // of this app, all its threads
    int cores = 1;
    std::uint64_t phone_busy = 0, phone_all = 0;  // ticks of all cores, of every app
    double thread = -1;            // of one core, the busiest thread; below 0: not known
};

struct PerfNumbers {
    double fps = 0, ms = 0;                       // of the last second, of the game's own frames; 0: nothing was shown
    double shown_fps = 0;                         // with the pictures made between them; 0: none were
    double low1 = 0, low01 = 0, longest_ms = 0;   // frame rate of the slowest 1 % and 0.1 %, the longest frame: of the last minute
    std::vector<float> graph;                     // the newest frames, oldest first
    double gpu = -1, cpu = -1, phone = -1, thread = -1;  // 0 to 1; below 0: not known
};

class PerfMeter {
public:
    void add(const PerfReading& reading);
    PerfNumbers numbers() const;
    static constexpr std::size_t kGraph = 120;

private:
    std::deque<std::pair<double, float>> minute_;  // when it was read, milliseconds
    std::deque<PerfReading> readings_;             // without their frames; a second of them
    double shown_ = 0;                             // when the last frame came
};

// "Steady", "Capped at 30 FPS" or "No limit", and a line about it. `limit` is the value of the option "fps".
std::pair<std::string, std::string> limit_words(const std::string& limit, bool boost);
std::string with_commas(std::uint64_t n);  // 23,260
std::string rate_text(double fps);         // "87", "4.6"
double low_rate(const std::vector<float>& longest_first, std::size_t one_in);  // of the longest of these frames, one in so many

}  // namespace via::app
