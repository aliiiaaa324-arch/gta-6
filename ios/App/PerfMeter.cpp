#include "PerfMeter.h"

#include <algorithm>
#include <cstdio>
#include <functional>

namespace via::app {

void PerfMeter::add(const PerfReading& r) {
    for (const float ms : r.frames)
        if (ms > 0) minute_.emplace_back(r.at, ms), shown_ = r.at;
    while (!minute_.empty() && minute_.front().first < r.at - 60) minute_.pop_front();
    readings_.push_back(r);
    readings_.back().frames.clear();
    while (readings_.size() > 2 && readings_[1].at <= r.at - 1) readings_.pop_front();
}

PerfNumbers PerfMeter::numbers() const {
    PerfNumbers n;
    if (readings_.empty()) return n;
    const PerfReading &first = readings_.front(), &last = readings_.back();
    n.thread = last.thread < 0 ? -1 : std::min(last.thread, 1.0);
    n.between = last.between;
    if (last.screen_samples > first.screen_samples)
        n.to_screen_ms = static_cast<double>(last.screen_ns - first.screen_ns) / static_cast<double>(last.screen_samples - first.screen_samples) / 1e6;
    if (const double seconds = last.at - first.at; seconds > 0) {
        const auto part = [](double of) { return std::clamp(of, 0.0, 1.0); };
        if (last.gpu_ns) n.gpu = part(static_cast<double>(last.gpu_ns - first.gpu_ns) / 1e9 / seconds);
        n.cpu = part((last.cpu_s - first.cpu_s) / seconds / std::max(last.cores, 1));
        if (last.phone_all > first.phone_all) n.phone = part(static_cast<double>(last.phone_busy - first.phone_busy) / static_cast<double>(last.phone_all - first.phone_all));
    }
    if (minute_.empty()) return n;

    const std::size_t from = minute_.size() - std::min(minute_.size(), kGraph);
    for (std::size_t i = from; i < minute_.size(); ++i) n.graph.push_back(minute_[i].second);
    if (last.at - shown_ < 2) {
        double sum = 0;
        std::size_t count = 0;
        for (auto it = minute_.rbegin(); it != minute_.rend() && sum < 1000; ++it) sum += it->second, ++count;
        n.ms = sum / static_cast<double>(count);
        n.fps = 1000 / n.ms;
        if (last.at > first.at && last.made > first.made) n.shown_fps = n.fps + static_cast<double>(last.made - first.made) / (last.at - first.at);
    }
    std::vector<float> slowest;
    for (const auto& [at, ms] : minute_) slowest.push_back(ms);
    std::sort(slowest.begin(), slowest.end(), std::greater<>());
    n.low1 = low_rate(slowest, 100), n.low01 = low_rate(slowest, 1000), n.longest_ms = slowest.front();
    return n;
}

std::pair<std::string, std::string> limit_words(const std::string& limit, bool boost) {
    const std::string more = boost ? "FPS Boost is on" : "";
    if (limit == "max") return {"No limit", boost ? more : "As many frames as the phone makes"};
    if (limit == "steady") return {"Steady", boost ? more : "The highest rate the phone holds"};
    return {"Capped at " + limit + " FPS", boost ? more : "Raise the frame rate in the Settings"};
}

double low_rate(const std::vector<float>& longest_first, std::size_t one_in) {
    const std::size_t count = std::max<std::size_t>(longest_first.size() / one_in, 1);
    double sum = 0;
    for (std::size_t i = 0; i < count; ++i) sum += longest_first[i];
    return 1000 * static_cast<double>(count) / sum;
}

std::string rate_text(double fps) {
    char b[32];
    std::snprintf(b, sizeof b, fps < 9.95 ? "%.1f" : "%.0f", fps);
    return b;
}

std::string between_words(bool on, int state) {
    if (!on) return "Off";
    switch (static_cast<BetweenState>(state)) {
        case BetweenState::metalfx: return "MetalFX";
        case BetweenState::light: return "Light";
        case BetweenState::slow: return "Paused: slow";
        case BetweenState::hot: return "Paused: hot";
        case BetweenState::none: break;
    }
    return "Waiting";
}

std::string with_commas(std::uint64_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<std::size_t>(i), 1, ',');
    return s;
}

}  // namespace via::app
