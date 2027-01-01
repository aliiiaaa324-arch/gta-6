#include "Recovery.h"

#include <algorithm>

namespace via::app {

namespace {

// What each step adds to the ones before it. The first is the mildest thing known to act on the cause; what makes the picture poorer or
// the game slower comes later.
const std::vector<Changes> kMemory = {
    {{"GTA6RT_TITLE_STREAM_MIB", "1792"}, {"graphics", "lightest"}, {"enlarged", "720"}, {"menus", "1080"}, {"textures", "2"}},
    {{"size", "360p"}, {"people", "fewest"}, {"cars", "fewest"}, {"far_models", "simplest"}, {"detail", "0.25"}, {"rays", "off"}},
};
const std::vector<Changes> kGpu = {
    {{"graphics", "lightest"}, {"size", "360p"}, {"enlarged", "720"}, {"sun_shadows", "off"}, {"lamps", "off"}, {"rays", "off"}, {"indirect", "off"}, {"far_models", "simplest"}},
    {{"GTA6RT_METAL_SUBMIT_AHEAD", "0"}, {"LEONIDA_SHORTCUTS", "0"}, {"GTA6RT_METAL_STAGE_ORDER", "0"}, {"upscaler", "metalfx-spatial"}},
};
const std::vector<Changes> kStoodStill = {
    {{"GTA6RT_METAL_COMPILE_THREADS", "4"}, {"people", "fewest"}, {"cars", "fewest"}, {"detail", "0.25"}},
    {{"GTA6RT_METAL_SUBMIT_AHEAD", "0"}, {"LEONIDA_SHORTCUTS", "0"}},
};
const std::vector<Changes> kCrash = {
    {{"GTA6RT_FEX_TSO", "full"}},
    {{"GTA6RT_METAL_SUBMIT_AHEAD", "0"}, {"LEONIDA_SHORTCUTS", "0"}},
    {{"GTA6RT_METAL_PCACHE", "0"}, {"GTA6RT_METAL_START_AT_RECORD", "0"}},
};

struct Way {
    char letter;
    int Steps::*step;
    const std::vector<Changes>& all;
};
const Way kWays[] = {{'m', &Steps::memory, kMemory}, {'g', &Steps::gpu, kGpu}, {'s', &Steps::stood_still, kStoodStill}, {'c', &Steps::crash, kCrash}};

// Whether `own` does what `value` is for: it is the same, or costs less still. The lists of these two go from the least to the most.
bool does_it(const std::string& key, const std::string& value, const std::string& own) {
    if (own == value) return true;
    if (key != "size" && key != "far_models") return false;
    for (const Option::Value& v : option(key).values)
        if (v.value == own || v.value == value) return v.value == own;
    return false;
}

}  // namespace

Steps steps_of(const std::string& text) {
    Steps s;
    for (size_t i = 0; i + 1 < text.size(); i += 2)
        for (const Way& w : kWays)
            if (w.letter == text[i] && text[i + 1] >= '0' && text[i + 1] <= '9') s.*w.step = std::min(text[i + 1] - '0', static_cast<int>(w.all.size()));
    return s;
}

std::string text_of(const Steps& s) {
    std::string out;
    for (const Way& w : kWays)
        if (s.*w.step) out += w.letter + std::to_string(s.*w.step);
    return out;
}

Steps after(Steps s, RunEnd::Cause cause, const ValueOf& own) {
    const char letter = cause == RunEnd::Cause::Memory ? 'm' : cause == RunEnd::Cause::Gpu ? 'g' : cause == RunEnd::Cause::StoodStill ? 's' : cause == RunEnd::Cause::Crash ? 'c' : 0;
    const size_t before = changes_of(s, own).size();
    for (const Way& w : kWays)
        while (w.letter == letter && s.*w.step < static_cast<int>(w.all.size())) {
            ++(s.*w.step);
            if (changes_of(s, own).size() > before) break;
        }
    return s;
}

Changes changes_of(const Steps& s, const ValueOf& own) {
    Changes out;
    for (const Way& w : kWays)
        for (int i = 0; i < s.*w.step; ++i)
            for (const auto& c : w.all[static_cast<size_t>(i)])
                if (!does_it(c.first, c.second, own(c.first)) && std::none_of(out.begin(), out.end(), [&](const auto& o) { return o.first == c.first; })) out.push_back(c);
    return out;
}

std::string words_of(const Changes& c) {
    std::string out;
    for (const auto& [key, value] : c) out += (out.empty() ? "" : ", ") + option(key).title + " " + label_of(option(key), value);
    return out;
}

}  // namespace via::app
