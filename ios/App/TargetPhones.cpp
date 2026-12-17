#include "TargetPhones.h"

#include <cstdio>

namespace via::app {

namespace {

constexpr uint64_t kMiB = 1ull << 20;
constexpr uint64_t kGiB = 1ull << 30;

std::string gib(uint64_t bytes) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f GiB", double(bytes) / double(kGiB));
    return b;
}

std::string range_gib(uint64_t low, uint64_t high) {
    char b[48];
    std::snprintf(b, sizeof b, "%.1f to %.1f GiB", double(low) / double(kGiB), double(high) / double(kGiB));
    return b;
}

// "iPhone18,2" -> 18 and 2. False for anything that is not exactly that shape.
bool parse_iphone(const std::string& s, int* major, int* minor) {
    if (s.compare(0, 6, "iPhone") != 0) return false;
    size_t i = 6;
    auto number = [&](int* out) {
        const size_t start = i;
        int v = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && i - start < 4) v = v * 10 + (s[i++] - '0');
        if (i == start) return false;
        *out = v;
        return true;
    };
    if (!number(major) || i >= s.size() || s[i] != ',') return false;
    ++i;
    return number(minor) && i == s.size();
}

}  // namespace

PhoneMatch classify_phone(const std::string& machine) {
    static const std::string kSimulatorSuffix = " (simulator)";
    PhoneMatch m;
    std::string id = machine;
    bool simulated = false;
    if (id.size() >= kSimulatorSuffix.size() &&
        id.compare(id.size() - kSimulatorSuffix.size(), kSimulatorSuffix.size(), kSimulatorSuffix) == 0) {
        simulated = true;
        id.resize(id.size() - kSimulatorSuffix.size());
    }
    m.identifier = id;
    if (simulated) {
        m.phone = Phone::Simulator;
        m.name = id.empty() ? "the iOS Simulator" : "the iOS Simulator (as " + id + ")";
        return m;
    }
    int major = 0, minor = 0;
    if (!parse_iphone(id, &major, &minor)) {
        m.phone = Phone::NotAnIphone;
        m.name = id.empty() ? "an unknown device" : id;
        return m;
    }
    // iPhone18,2 is the 17 Pro Max. The 18 Pro Max is listed under two identifiers (the two modem variants, A3473 and A3717 in
    // public device lists); that list comes from the web, not from a phone seen by this project.
    if (id == "iPhone18,2") {
        m.phone = Phone::Iphone17ProMax;
        m.name = "iPhone 17 Pro Max";
    } else if (id == "iPhone19,3" || id == "iPhone19,7") {
        m.phone = Phone::Iphone18ProMax;
        m.name = "iPhone 18 Pro Max";
    } else if (major >= 19) {
        m.phone = Phone::NewerIphone;
        m.name = "a newer iPhone (" + id + ")";
    } else {
        m.phone = Phone::OtherIphone;
        m.name = id;
    }
    return m;
}

const std::vector<MemoryPhase>& memory_phases() {
    // From host/src/governor/STATUS.md (process footprint on a Mac under Rosetta, Series S profile): the governor's line at each
    // stage change over runs A to E, lowest and highest. The open world's top is the footprint at the "out of GPU memory"
    // moments (11.0 to 13.7 GiB).
    static const std::vector<MemoryPhase> phases = {
        {"landing", "Landing page and menus", 4073 * kMiB, 4321 * kMiB},
        {"story", "Story mode loading", 6305 * kMiB, 6611 * kMiB},
        {"world", "Open world", 11000 * kMiB, 14029 * kMiB},
    };
    return phases;
}

Fit fit_of(uint64_t may_hold_bytes, const MemoryPhase& phase) {
    if (may_hold_bytes == 0) return Fit::Unknown;
    if (may_hold_bytes >= phase.need_high + phase.need_high / 10) return Fit::Fits;
    if (may_hold_bytes >= phase.need_low) return Fit::Tight;
    return Fit::TooSmall;
}

const char* fit_name(Fit f) {
    switch (f) {
        case Fit::Fits: return "fits";
        case Fit::Tight: return "tight";
        case Fit::TooSmall: return "too small";
        case Fit::Unknown: break;
    }
    return "not measured";
}

std::vector<FitRow> evaluate_memory_fit(uint64_t may_hold_bytes) {
    std::vector<FitRow> rows;
    for (const MemoryPhase& p : memory_phases()) {
        FitRow r;
        r.key = std::string("fit_") + p.key;
        r.fit = fit_of(may_hold_bytes, p);
        const std::string need = "Needs " + range_gib(p.need_low, p.need_high) + " (measured on a Mac).";
        switch (r.fit) {
            case Fit::Fits:
                r.title = std::string(p.title) + ": fits";
                r.detail = need + " This app may hold " + gib(may_hold_bytes) + ".";
                break;
            case Fit::Tight:
                r.title = std::string(p.title) + ": may fit, tight";
                r.detail = need + " This app may hold " + gib(may_hold_bytes) +
                           ": it could fit with little room, and only if the engine keeps its pools smaller than it did on the Mac.";
                break;
            case Fit::TooSmall:
                r.title = std::string(p.title) + ": more than this phone lets the app hold";
                r.detail = need + " This app may hold " + gib(may_hold_bytes) + ".";
                break;
            case Fit::Unknown:
                r.title = std::string(p.title) + ": not measured here";
                r.detail = need + " The limit of this process is not known on this device.";
                break;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

Fit overall_fit(const std::vector<FitRow>& rows) {
    if (rows.empty()) return Fit::Unknown;
    bool all_fit = true;
    for (const FitRow& r : rows) {
        if (r.fit == Fit::Unknown) return Fit::Unknown;
        if (r.fit != Fit::Fits) all_fit = false;
    }
    if (all_fit) return Fit::Fits;
    // The first two phases (landing, story) decide whether the title can start at all.
    for (size_t i = 0; i < rows.size() && i < 2; ++i)
        if (rows[i].fit == Fit::TooSmall) return Fit::TooSmall;
    return Fit::Tight;
}

std::string format_target_report(const PhoneMatch& phone, uint64_t physical_bytes, uint64_t may_hold_bytes,
                                 const std::vector<FitRow>& rows) {
    std::string out = "target phones (iPhone 17 Pro Max, iPhone 18 Pro Max)\n";
    out += "  this device: " + phone.name;
    if (!phone.identifier.empty() && phone.name.find(phone.identifier) == std::string::npos) out += " (" + phone.identifier + ")";
    out += phone.target() ? " [one of the two targets]\n" : " [not one of the two targets]\n";
    out += "  physical memory: " + (physical_bytes ? gib(physical_bytes) : std::string("not known")) + "\n";
    out += "  this app may hold: " + (may_hold_bytes ? gib(may_hold_bytes) : std::string("not known")) + "\n";
    for (const FitRow& r : rows) out += "  " + r.key + ": " + fit_name(r.fit) + ". " + r.detail + "\n";
    out += std::string("  overall: ") + fit_name(overall_fit(rows)) + "\n";
    return out;
}

}  // namespace via::app
