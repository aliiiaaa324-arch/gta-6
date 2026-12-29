#pragma once

// Which kind of controller is connected, how its buttons are named on the controller, and what the title receives for
// them. Plain C++17 with no Apple headers, so the unit tests run on any host; the UIKit app only calls it.
//
// The title reads an Xbox-style gamepad through GameInput (shims_gdk/src/gameinput_pad.h): fourteen buttons, two
// triggers and two sticks. A PlayStation controller reaches it through GameController, and every button lands on the
// Xbox input in the same position: Cross is A, Circle is B, Square is X, Triangle is Y, L1/R1 are the bumpers, L2/R2
// the triggers, L3/R3 the stick clicks, Options is Menu and Create (Share on a DualShock 4) is View. The PS button and
// the touchpad click have no GameInput equivalent: they are not sent.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// GameInput's pad state and button bits: header-only, no windows.h and no AppKit (shared with the engine backend).
#include "../../shims_gdk/src/gameinput_pad.h"

namespace via::app {

using PadState = rt::gameinput_mac::PadState;

enum class PadFamily { Unknown = 0, DualSense, DualShock4, Xbox, SwitchPro, Other };

// From GCController.vendorName and GCController.productCategory (either may be empty). Case-insensitive.
PadFamily classify_pad(std::string_view vendor_name, std::string_view product_category);
const char* family_name(PadFamily f);
inline bool is_playstation(PadFamily f) { return f == PadFamily::DualSense || f == PadFamily::DualShock4; }

// The fourteen GameInput gamepad buttons in bit order (rt::gameinput_mac::btn: Menu = bit 0 ... RightThumb = bit 13).
constexpr int kButtonCount = 14;
uint32_t button_bit(int index);
const char* gameinput_button_name(int index);

// What the button at `index` is called on the controller, and the two triggers.
struct Labels {
    const char* button[kButtonCount];
    const char* left_trigger;
    const char* right_trigger;
};
const Labels& labels_for(PadFamily f);

// "Cross, R1, R2 71%" for what is pressed; "nothing pressed" when it is not. Triggers count from 5 %.
std::string describe_pressed(const PadState& s, PadFamily f);

// One line per input: the name on the controller and the input the title sees ("Cross" -> "A").
struct MappingRow {
    std::string physical;
    std::string title;
};
std::vector<MappingRow> mapping_rows(PadFamily f);

// Buttons the controller has that the title never receives.
std::vector<std::string> not_sent_to_title(PadFamily f);

// "82 % (discharging)". `state` is GameInputBatteryStatus as gameinput_gc.mm reports it: 1 discharging, 2 full,
// 3 charging, anything else unknown; `level` is 0..1, a negative or non-finite value means unknown.
std::string battery_text(float level, int state);

// "+0.35 -0.62"
std::string stick_text(float x, float y);

// The on-screen controls' state (TouchControlsView.h: VIaPadState with Pocket VI's own button bits) in GameInput's terms.
// Sticks are -1 ... 1 with up positive, triggers 0 ... 1, as GameInput wants them.
namespace touch_bit {
constexpr uint32_t A = 1u << 0, B = 1u << 1, X = 1u << 2, Y = 1u << 3, LB = 1u << 4, RB = 1u << 5, Start = 1u << 6,
                   Back = 1u << 7, L3 = 1u << 8, R3 = 1u << 9, Up = 1u << 10, Down = 1u << 11, Left = 1u << 12, Right = 1u << 13;
}
struct TouchState {
    uint32_t buttons = 0;
    float lx = 0, ly = 0, rx = 0, ry = 0, lt = 0, rt = 0;
};
PadState pad_state_from_touch(const TouchState& t);

}  // namespace via::app
