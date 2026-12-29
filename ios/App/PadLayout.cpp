// The arrangement is that of BareMetal VI's launcher on an iPhone; the inputs are the usual ones of the series on an Xbox controller, and
// the person can change each.
#include "PadLayout.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "PadProfile.h"

namespace via::app {

namespace {
using I = PadInput;

std::vector<PadButton> with_upper_row(std::vector<PadButton> rest) {
    std::vector<PadButton> all = {
        {.id = "camera", .name = "Camera", .symbol = "camera.fill", .input = I::View, .x = 0.356, .y = 0.071, .size = 47, .stays = true},
        {.id = "phone", .name = "Phone", .symbol = "iphone", .input = I::Up, .x = 0.413, .y = 0.071, .size = 47, .stays = true},
        {.id = "map", .name = "Map", .symbol = "map.fill", .input = I::Menu, .x = 0.471, .y = 0.071, .size = 47, .stays = true},
        {.id = "pause", .name = "Pause", .symbol = "pause.fill", .input = I::Menu, .x = 0.529, .y = 0.071, .size = 47, .stays = true},
        {.id = "menu", .name = "Settings", .symbol = "slider.horizontal.3", .input = I::AppMenu, .x = 0.587, .y = 0.071, .size = 47, .stays = true},
        {.id = "layout", .name = "Walking or driving", .symbol = "gamecontroller.fill", .input = I::NextLayout, .x = 0.644, .y = 0.071, .size = 47, .stays = true},
    };
    all.insert(all.end(), rest.begin(), rest.end());
    return all;
}
}  // namespace

const std::vector<PadButton>& pad_buttons(bool driving) {
    static const std::vector<PadButton> walk = with_upper_row({
        {.id = "ability", .name = "Special ability", .symbol = "bolt.fill", .input = I::L3R3, .x = 0.134, .y = 0.369},
        {.id = "behind", .name = "Look behind", .symbol = "arrow.uturn.backward", .input = I::R3, .x = 0.199, .y = 0.369},
        {.id = "music", .name = "Music", .symbol = "music.note", .input = I::Left, .x = 0.264, .y = 0.369},
        {.id = "stick", .name = "Move", .input = I::LeftStick, .x = 0.199, .y = 0.630, .size = 126},
        {.id = "weapons", .name = "Weapons", .symbol = "own.wheel", .input = I::LB, .x = 0.704, .y = 0.369},
        {.id = "more", .name = "More", .symbol = "ellipsis", .input = I::Right, .x = 0.780, .y = 0.369},
        {.id = "enter", .name = "Get in", .symbol = "door.left.hand.open", .input = I::Y, .x = 0.871, .y = 0.369},
        {.id = "run", .name = "Run", .symbol = "figure.run", .input = I::A, .x = 0.704, .y = 0.509},
        {.id = "jump", .name = "Jump", .symbol = "arrow.up", .input = I::X, .x = 0.780, .y = 0.509},
        {.id = "hit", .name = "Hit", .symbol = "figure.boxing", .input = I::B, .x = 0.871, .y = 0.509},
        {.id = "crouch", .name = "Crouch", .symbol = "figure.cooldown", .input = I::L3, .x = 0.704, .y = 0.675},
        {.id = "aim", .name = "Aim", .symbol = "scope", .input = I::LT, .x = 0.780, .y = 0.675, .size = 78, .camera = true},
        {.id = "fire", .name = "Fire", .symbol = "own.pistol", .input = I::RT, .x = 0.871, .y = 0.675, .size = 78, .camera = true},
        {.id = "people", .name = "Other character", .symbol = "person.2.fill", .input = I::Down, .x = 0.704, .y = 0.844},
        {.id = "cover", .name = "Take cover", .symbol = "shield.lefthalf.filled", .input = I::RB, .x = 0.780, .y = 0.860},
    });
    static const std::vector<PadButton> drive = with_upper_row({
        {.id = "d.behind", .name = "Look behind", .symbol = "arrow.uturn.backward", .input = I::R3, .x = 0.134, .y = 0.369},
        {.id = "d.horn", .name = "Horn", .symbol = "horn.fill", .input = I::L3, .x = 0.199, .y = 0.369},
        {.id = "d.radio", .name = "Radio", .symbol = "radio.fill", .input = I::Left, .x = 0.264, .y = 0.369},
        {.id = "d.stick", .name = "Steer", .input = I::LeftStick, .x = 0.199, .y = 0.630, .size = 126},
        {.id = "d.lights", .name = "Lights", .symbol = "headlight.high.beam.fill", .input = I::Right, .x = 0.704, .y = 0.369},
        {.id = "d.film", .name = "Film camera", .symbol = "video.fill", .input = I::B, .x = 0.780, .y = 0.369},
        {.id = "d.exit", .name = "Get out", .symbol = "door.left.hand.open", .input = I::Y, .x = 0.871, .y = 0.369},
        {.id = "d.weapons", .name = "Weapons", .symbol = "own.wheel", .input = I::X, .x = 0.704, .y = 0.509},
        {.id = "d.fire", .name = "Fire", .symbol = "own.pistol", .input = I::LB, .x = 0.780, .y = 0.509, .camera = true},
        {.id = "d.handbrake", .name = "Handbrake", .symbol = "parkingsign.brakesignal", .input = I::RB, .x = 0.704, .y = 0.675},
        {.id = "d.brake", .name = "Brake", .symbol = "brakesignal", .input = I::LT, .x = 0.780, .y = 0.675, .size = 78},
        {.id = "d.gas", .name = "Accelerate", .symbol = "pedal.accelerator.fill", .input = I::RT, .x = 0.871, .y = 0.675, .size = 78},
    });
    return driving ? drive : walk;
}

PadPlace usual_place(const PadButton& b) { return {b.x, b.y, 1, false, b.input}; }

PadPlace in_range(PadPlace p) {
    const auto within = [](double v, double least, double most, double usual) { return std::isfinite(v) ? std::clamp(v, least, most) : usual; };
    p.x = within(p.x, 0.02, 0.98, 0.5);
    p.y = within(p.y, 0.04, 0.96, 0.5);
    p.scale = within(p.scale, kLeastPadScale, kMostPadScale, 1);
    if (p.input < PadInput::None || p.input > PadInput::NextLayout) p.input = PadInput::None;
    return p;
}

std::string text_of(const PadPlace& p) {
    char b[96];
    std::snprintf(b, sizeof b, "%d %d %d %d %d", static_cast<int>(std::lround(p.x * 10000)), static_cast<int>(std::lround(p.y * 10000)),
                  static_cast<int>(std::lround(p.scale * 100)), p.hidden ? 1 : 0, static_cast<int>(p.input));
    return b;
}

std::optional<PadPlace> place_of(const std::string& text) {
    int x, y, scale, hidden, input;
    if (std::sscanf(text.c_str(), "%9d %9d %9d %9d %9d", &x, &y, &scale, &hidden, &input) != 5) return std::nullopt;
    return in_range({x / 10000.0, y / 10000.0, scale / 100.0, hidden != 0, static_cast<PadInput>(input)});
}

uint32_t input_bits(PadInput input) {
    using namespace touch_bit;
    switch (input) {
        case I::A: return A;
        case I::B: return B;
        case I::X: return X;
        case I::Y: return Y;
        case I::LB: return LB;
        case I::RB: return RB;
        case I::L3: return L3;
        case I::R3: return R3;
        case I::L3R3: return L3 | R3;
        case I::Up: return Up;
        case I::Down: return Down;
        case I::Left: return Left;
        case I::Right: return Right;
        case I::View: return Back;
        case I::Menu: return Start;
        case I::None: case I::LeftStick: case I::LT: case I::RT: case I::AppMenu: case I::NextLayout: return 0;
    }
    return 0;
}

const std::vector<PadInput>& choosable_inputs() {
    static const std::vector<PadInput> all = {I::A, I::B, I::X, I::Y, I::LB, I::RB, I::LT, I::RT, I::L3, I::R3, I::L3R3, I::Up, I::Down, I::Left, I::Right, I::View, I::Menu};
    return all;
}

std::string input_name(PadInput input) {
    static const char* const names[] = {"Nothing", "Left stick", "A", "B", "X", "Y", "LB", "RB", "Left trigger", "Right trigger", "L3", "R3", "L3 and R3",
                                        "D-pad up", "D-pad down", "D-pad left", "D-pad right", "View", "Menu", "Settings", "Layout"};
    return names[static_cast<int>(input)];
}

}  // namespace via::app
