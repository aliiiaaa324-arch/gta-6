#include "PadProfile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace gi = rt::gameinput_mac;

namespace via::app {

namespace {

std::string lower(std::string_view v) {
    std::string s(v);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// Index order = rt::gameinput_mac::btn bit order.
const char* const kGameInputNames[kButtonCount] = {"Menu", "View", "A",  "B",  "X",  "Y", "D-pad up",
                                                   "D-pad down", "D-pad left", "D-pad right", "LB", "RB", "LS", "RS"};

const Labels kDualSense = {{"Options", "Create", "Cross", "Circle", "Square", "Triangle", "D-pad up", "D-pad down",
                            "D-pad left", "D-pad right", "L1", "R1", "L3", "R3"},
                           "L2", "R2"};
const Labels kDualShock4 = {{"Options", "Share", "Cross", "Circle", "Square", "Triangle", "D-pad up", "D-pad down",
                             "D-pad left", "D-pad right", "L1", "R1", "L3", "R3"},
                            "L2", "R2"};
// Xbox, and every controller without a profile of its own: named by position on the Xbox layout.
const Labels kXbox = {{"Menu", "View", "A", "B", "X", "Y", "D-pad up", "D-pad down", "D-pad left", "D-pad right", "LB",
                       "RB", "LS", "RS"},
                      "LT", "RT"};

}  // namespace

PadFamily classify_pad(std::string_view vendor_name, std::string_view product_category) {
    const std::string s = lower(vendor_name) + " " + lower(product_category);
    if (has(s, "dualsense")) return PadFamily::DualSense;
    if (has(s, "dualshock") || has(s, "ds4")) return PadFamily::DualShock4;
    if (has(s, "xbox")) return PadFamily::Xbox;
    if (has(s, "switch") || has(s, "nintendo") || has(s, "joy-con") || has(s, "pro controller")) return PadFamily::SwitchPro;
    if (vendor_name.empty() && product_category.empty()) return PadFamily::Unknown;
    return PadFamily::Other;
}

const char* family_name(PadFamily f) {
    switch (f) {
        case PadFamily::DualSense: return "DualSense";
        case PadFamily::DualShock4: return "DualShock 4";
        case PadFamily::Xbox: return "Xbox";
        case PadFamily::SwitchPro: return "Switch Pro";
        case PadFamily::Other: return "Other controller";
        case PadFamily::Unknown: break;
    }
    return "Unknown";
}

uint32_t button_bit(int index) { return index >= 0 && index < kButtonCount ? (1u << index) : 0u; }

const char* gameinput_button_name(int index) { return index >= 0 && index < kButtonCount ? kGameInputNames[index] : ""; }

const Labels& labels_for(PadFamily f) {
    switch (f) {
        case PadFamily::DualSense: return kDualSense;
        case PadFamily::DualShock4: return kDualShock4;
        default: return kXbox;
    }
}

std::string describe_pressed(const PadState& s, PadFamily f) {
    const Labels& l = labels_for(f);
    std::string out;
    auto add = [&](const std::string& part) {
        if (!out.empty()) out += ", ";
        out += part;
    };
    for (int i = 0; i < kButtonCount; ++i)
        if (s.buttons & button_bit(i)) add(l.button[i]);
    auto trigger = [&](const char* name, float v) {
        if (v < 0.05f) return;
        char buf[16];
        std::snprintf(buf, sizeof buf, " %d%%", static_cast<int>(std::lround(std::min(v, 1.0f) * 100.0f)));
        add(std::string(name) + buf);
    };
    trigger(l.left_trigger, s.lt);
    trigger(l.right_trigger, s.rt);
    return out.empty() ? "nothing pressed" : out;
}

std::vector<MappingRow> mapping_rows(PadFamily f) {
    const Labels& l = labels_for(f);
    // Same order as the controller's layout: face buttons, bumpers, triggers, stick clicks, menu buttons, d-pad.
    const int order[] = {2, 3, 4, 5, 10, 11};
    std::vector<MappingRow> rows;
    for (int i : order) rows.push_back({l.button[i], kGameInputNames[i]});
    rows.push_back({l.left_trigger, "LT"});
    rows.push_back({l.right_trigger, "RT"});
    rows.push_back({l.button[12], kGameInputNames[12]});
    rows.push_back({l.button[13], kGameInputNames[13]});
    rows.push_back({l.button[0], kGameInputNames[0]});
    rows.push_back({l.button[1], kGameInputNames[1]});
    rows.push_back({"D-pad", "D-pad"});
    return rows;
}

std::vector<std::string> not_sent_to_title(PadFamily f) {
    switch (f) {
        case PadFamily::DualSense:
            return {"PS button", "Touchpad click", "Touchpad finger position", "Gyro and accelerometer"};
        case PadFamily::DualShock4:
            return {"PS button", "Touchpad click", "Touchpad finger position", "Gyro and accelerometer"};
        case PadFamily::Xbox: return {"Xbox button"};
        case PadFamily::SwitchPro: return {"Home button"};
        default: return {};
    }
}

std::string battery_text(float level, int state) {
    std::string out;
    if (std::isfinite(level) && level >= 0.0f) {
        char buf[16];
        std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(std::min(level, 1.0f) * 100.0f)));
        out = buf;
    } else {
        out = "unknown";
    }
    switch (state) {
        case 1: out += " (discharging)"; break;
        case 2: out += " (full)"; break;
        case 3: out += " (charging)"; break;
        default: break;
    }
    return out;
}

std::string stick_text(float x, float y) {
    auto tidy = [](float v) { return std::fabs(v) < 0.005f ? 0.0f : v; };
    char buf[32];
    std::snprintf(buf, sizeof buf, "%+.2f %+.2f", tidy(x), tidy(y));
    return buf;
}

PadState pad_state_from_touch(const TouchState& t) {
    gi::PadElements e;
    e.a = t.buttons & touch_bit::A;
    e.b = t.buttons & touch_bit::B;
    e.x = t.buttons & touch_bit::X;
    e.y = t.buttons & touch_bit::Y;
    e.left_shoulder = t.buttons & touch_bit::LB;
    e.right_shoulder = t.buttons & touch_bit::RB;
    e.menu = t.buttons & touch_bit::Start;
    e.options = t.buttons & touch_bit::Back;  // View
    e.left_thumb = t.buttons & touch_bit::L3;
    e.right_thumb = t.buttons & touch_bit::R3;
    e.up = t.buttons & touch_bit::Up;
    e.down = t.buttons & touch_bit::Down;
    e.left = t.buttons & touch_bit::Left;
    e.right = t.buttons & touch_bit::Right;
    e.lx = t.lx, e.ly = t.ly, e.rx = t.rx, e.ry = t.ry;
    e.left_trigger = t.lt, e.right_trigger = t.rt;
    return gi::pad_state_from_elements(e);  // clamps, and turns NaN into 0
}

}  // namespace via::app
