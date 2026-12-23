#pragma once

// GTA6RT_METAL_LEFT_OUT=1 (the iPhone app's developer build): a line for everything the layer leaves out of the picture, as soon as it
// does. The work report counts the same things every few seconds; here each pipeline, compute pass and texture has a line of its own for
// each reason: the first time, again at the 100th, 10,000th ... time, and one when it is there again.

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace leonida {

class LeftOut {
public:
    enum class Kind : std::uint8_t { draw, compute, texture };

    static bool on() {
        static const bool v = [] {
            const char* e = std::getenv("GTA6RT_METAL_LEFT_OUT");
            return e && *e == '1';
        }();
        return v;
    }

    // `detail`: what kind of draw it is, the size of a texture. `passing`: the reason ends by itself, as a compile does. Returns the line to
    // print, or nothing.
    std::string add(Kind kind, const std::string& name, const std::string& detail, const std::string& reason, bool passing, double now) {
        std::lock_guard lock(mutex_);
        const auto key = std::make_pair(name, reason);
        auto it = entries_.find(key);
        if (it == entries_.end()) {
            if (entries_.size() >= kMost) return full_ ? "" : (full_ = true, "error: more than " + std::to_string(kMost) + " different things were left out: new ones get no line");
            it = entries_.emplace(key, Entry{}).first;
        }
        Entry& e = it->second;
        if (!e.out) e.since = now, e.times = 0;
        e.kind = kind, e.detail = detail, e.passing = passing, e.out = true, e.last = now;
        ++e.times;
        const std::uint64_t n = ++e.total;
        std::uint64_t mark = 100;
        while (mark < n) mark *= 100;
        if (n != 1 && n != mark) return "";
        e.said = true;
        std::string line = text(key, e, passing ? "warning: not " : "error: not ", passing ? " yet: " : ": ");
        return n == 1 ? line : line + " (" + times(n) + ")";
    }

    // It is there again. A line only where one said that it was not.
    std::string back(const std::string& name, double now) {
        std::lock_guard lock(mutex_);
        std::string line;
        for (auto it = entries_.lower_bound({name, ""}); it != entries_.end() && it->first.first == name; ++it) {
            Entry& e = it->second;
            if (e.out && e.said && line.empty()) {
                char after[48];
                std::snprintf(after, sizeof after, ", after %.1f s, left out ", now - e.since);
                line = std::string("note: ") + kWords[int(e.kind)] + " again: " + name + after + times(e.times);
            }
            e.out = e.said = false;
        }
        return line;
    }

    // What was left out in the last `seconds`, a line each.
    std::vector<std::string> now(double at, double seconds) const {
        std::lock_guard lock(mutex_);
        std::vector<std::string> lines;
        for (const auto& [key, e] : entries_)
            if (e.out && at - e.last <= seconds)
                lines.push_back(text(key, e, e.passing ? "warning: still not " : "error: still not ", ": ") + " (" + times(e.times) + ")");
        return lines;
    }

private:
    static constexpr std::size_t kMost = 20000;
    static constexpr const char* kWords[] = {"drawn", "run", "shown"};
    struct Entry {
        Kind kind = Kind::draw;
        std::string detail;
        bool passing = false, out = false, said = false;
        double since = 0, last = 0;
        std::uint64_t times = 0, total = 0;  // since it was there last, and in all
    };
    static std::string times(std::uint64_t n) { return n == 1 ? "once" : std::to_string(n) + " times"; }
    static std::string text(const std::pair<std::string, std::string>& key, const Entry& e, const char* before, const char* after) {
        return before + std::string(kWords[int(e.kind)]) + after + key.first + " (" + e.detail + "): " + key.second;
    }
    mutable std::mutex mutex_;
    std::map<std::pair<std::string, std::string>, Entry> entries_;  // by name and reason
    bool full_ = false;
};

}  // namespace leonida
