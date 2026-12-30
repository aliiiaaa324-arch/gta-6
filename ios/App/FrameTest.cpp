#include "FrameTest.h"

#include <algorithm>
#include <cstdio>
#include <functional>

namespace via::app {

namespace {

std::string number(const char* format, double value) {
    char b[32];
    std::snprintf(b, sizeof b, format, value);
    return b;
}
std::string percent(double part) { return part < 0 ? "–" : number("%.0f%%", part * 100); }

}  // namespace

void FrameTest::add(const Reading& r) {
    if (begun_ && !r.away) {
        const bool all = warm_ >= kWarmUp;
        int frames = 0;
        for (const float ms : r.of.frames) {
            if (ms <= 0) continue;
            if (warm_ < kWarmUp) warm_ += ms / 1000;
            else frames_.push_back(ms), measured_ += ms / 1000, ++frames;
        }
        if (const double seconds = r.of.at - before_.of.at; all && seconds > 0) {
            seconds_ += seconds;
            gpu_s_ += static_cast<double>(r.of.gpu_ns - before_.of.gpu_ns) / 1e9;
            cpu_s_ += (r.of.cpu_s - before_.of.cpu_s) / std::max(r.of.cores, 1);
            thread_s_ += std::max(r.of.thread, 0.0) * seconds;
            draws_ += static_cast<double>(r.draws - before_.draws);
            drawn_ += frames;
        }
        memory_ = std::max(memory_, r.memory);
    }
    before_ = r;
    begun_ = true;
}

double FrameTest::left() const { return std::max(kWarmUp - warm_, 0.0) + std::max(kMeasured - measured_, 0.0); }

FrameTestResult FrameTest::result() const {
    FrameTestResult r;
    r.memory = memory_;
    if (frames_.empty()) return r;
    r.frames = static_cast<int>(frames_.size());
    r.seconds = measured_;
    r.fps = r.frames / measured_;
    std::vector<float> longest = frames_;
    std::sort(longest.begin(), longest.end(), std::greater<>());
    r.low1 = low_rate(longest, 100);
    r.longest_ms = longest.front();
    if (seconds_ > 0) {
        const auto part = [&](double seconds) { return std::clamp(seconds / seconds_, 0.0, 1.0); };
        if (before_.of.gpu_ns) r.gpu = part(gpu_s_);
        r.cpu = part(cpu_s_);
        if (before_.of.thread >= 0) r.thread = part(thread_s_);
    }
    if (drawn_ > 0) r.draws = draws_ / drawn_;
    return r;
}

std::string line_of(const FrameTestResult& r) {
    return rate_text(r.fps) + " FPS, slowest 1% " + rate_text(r.low1) + " FPS, longest frame " + number("%.0f ms", r.longest_ms);
}

std::string limit_of(const FrameTestResult& r) {
    if (r.fps > 114) return "The display";  // 120 a second is the most it shows
    if (r.gpu >= 0.85) return "The graphics chip";
    if (r.thread >= 0.8) return "One processor thread";
    return "Waits in between";
}

std::vector<std::pair<std::string, std::string>> rows_of(const FrameTestResult& r) {
    return {
        {"Slowest 1%", rate_text(r.low1) + " FPS"},
        {"Longest frame", number("%.0f ms", r.longest_ms)},
        {"Draws in a frame", r.draws > 0 ? with_commas(static_cast<std::uint64_t>(r.draws + 0.5)) : "–"},
        {"Graphics chip", percent(r.gpu)},
        {"Processor", percent(r.cpu)},
        {"Held back by", limit_of(r)},
        {"Memory", r.memory < 1000000000 ? number("%.0f MB", static_cast<double>(r.memory) / 1e6) : number("%.1f GB", static_cast<double>(r.memory) / 1e9)},
    };
}

}  // namespace via::app
