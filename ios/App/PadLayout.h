#pragma once

// The on-screen buttons: where they are, how large, and what each one presses, for walking and for driving. The person can move, resize and
// hide every one of them and give it another input (UI/PadEditorViewController.h); that is kept as text, a PadPlace for each button.
//
// Plain C++, no Foundation: tests/pad_layout_test.cpp runs on Linux and macOS and in the Simulator.

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace via::app {

enum class PadInput {
    None, LeftStick, A, B, X, Y, LB, RB, LT, RT, L3, R3, L3R3, Up, Down, Left, Right, View, Menu,
    AppMenu,     // the menu over the game
    NextLayout,  // walking, driving, only the upper row
};

struct PadButton {
    std::string id;      // in the stored places
    std::string name;    // "Fire"
    std::string symbol = {};  // an SF Symbol, or "own.pistol", "own.wheel"
    PadInput input = PadInput::None;
    double x = 0, y = 0;  // of its centre, parts of the screen
    double size = 52;     // points on a screen 440 high
    bool camera = false;  // a drag that starts on it turns the camera
    bool stays = false;   // in the upper row, whatever the layout
};

const std::vector<PadButton>& pad_buttons(bool driving);

struct PadPlace {
    double x = 0, y = 0, scale = 1;
    bool hidden = false;
    PadInput input = PadInput::None;
};
constexpr double kLeastPadScale = 0.5, kMostPadScale = 2;

PadPlace usual_place(const PadButton& b);
PadPlace in_range(PadPlace p);
std::string text_of(const PadPlace& p);
std::optional<PadPlace> place_of(const std::string& text);

// A button as BareMetal VI's launcher keeps it (controls.json): its centre in points from a corner or from the middle of the upper edge of
// the safe area, for one of its scenes ("onFoot", "car", ...).
struct ForeignButton {
    std::string scene, id, from;
    double x = 0, y = 0, size = 0;
    bool shown = true, pedal = false;  // a pedal is `size` high and a little over half as wide
};
struct TakenLayout {
    std::vector<std::pair<std::string, PadPlace>> places;  // of a button's id; what it presses stays the app's usual input
    std::vector<std::string> without;                      // names in the file, of walking and driving, that have no button here
};
TakenLayout taken_layout(const std::vector<ForeignButton>& buttons);

uint32_t input_bits(PadInput input);  // of touch_bit (PadProfile.h); 0 for the sticks, the triggers and what is the app's own
const std::vector<PadInput>& choosable_inputs();
std::string input_name(PadInput input);  // "A", "Left trigger"

}  // namespace via::app
