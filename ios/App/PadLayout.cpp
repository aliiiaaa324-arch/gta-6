// The arrangement is one made in BareMetal VI's launcher on an iPhone; the inputs are the usual ones of the series on an Xbox controller, and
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
        {.id = "camera", .name = "Camera", .symbol = "camera.fill", .input = I::View, .x = 0.359, .y = 0.070, .size = 46, .stays = true},
        {.id = "phone", .name = "Phone", .symbol = "iphone", .input = I::Up, .x = 0.415, .y = 0.070, .size = 46, .stays = true},
        {.id = "map", .name = "Map", .symbol = "map.fill", .input = I::Menu, .x = 0.472, .y = 0.070, .size = 46, .stays = true},
        {.id = "pause", .name = "Pause", .symbol = "pause.fill", .input = I::Menu, .x = 0.528, .y = 0.070, .size = 46, .stays = true},
        {.id = "menu", .name = "Settings", .symbol = "slider.horizontal.3", .input = I::AppMenu, .x = 0.585, .y = 0.070, .size = 46, .stays = true},
        {.id = "layout", .name = "Walking or driving", .symbol = "gamecontroller.fill", .input = I::NextLayout, .x = 0.641, .y = 0.070, .size = 46, .stays = true},
    };
    all.insert(all.end(), rest.begin(), rest.end());
    return all;
}
}  // namespace

const std::vector<PadButton>& pad_buttons(bool driving) {
    static const std::vector<PadButton> walk = with_upper_row({
        {.id = "ability", .name = "Special ability", .symbol = "bolt.fill", .input = I::L3R3, .x = 0.132, .y = 0.384},
        {.id = "behind", .name = "Look behind", .symbol = "arrow.uturn.backward", .input = I::R3, .x = 0.195, .y = 0.384},
        {.id = "music", .name = "Music", .symbol = "music.note", .input = I::Left, .x = 0.257, .y = 0.384},
        {.id = "stick", .name = "Move", .input = I::LeftStick, .x = 0.208, .y = 0.630, .size = 124},
        {.id = "weapons", .name = "Weapons", .symbol = "own.wheel", .input = I::LB, .x = 0.711, .y = 0.384},
        {.id = "more", .name = "More", .symbol = "ellipsis", .input = I::Right, .x = 0.787, .y = 0.384},
        {.id = "enter", .name = "Get in", .symbol = "door.left.hand.open", .input = I::Y, .x = 0.874, .y = 0.384},
        {.id = "run", .name = "Run", .symbol = "figure.run", .input = I::A, .x = 0.711, .y = 0.520},
        {.id = "jump", .name = "Jump", .symbol = "arrow.up", .input = I::X, .x = 0.787, .y = 0.520},
        {.id = "hit", .name = "Hit", .symbol = "figure.boxing", .input = I::B, .x = 0.874, .y = 0.520},
        {.id = "crouch", .name = "Crouch", .symbol = "figure.cooldown", .input = I::L3, .x = 0.711, .y = 0.684},
        {.id = "aim", .name = "Aim", .symbol = "scope", .input = I::LT, .x = 0.787, .y = 0.684, .size = 76, .camera = true},
        {.id = "fire", .name = "Fire", .symbol = "own.pistol", .input = I::RT, .x = 0.874, .y = 0.684, .size = 76, .camera = true},
        {.id = "people", .name = "Other character", .symbol = "person.2.fill", .input = I::Down, .x = 0.711, .y = 0.848},
        {.id = "cover", .name = "Take cover", .symbol = "shield.lefthalf.filled", .input = I::RB, .x = 0.787, .y = 0.848},
    });
    static const std::vector<PadButton> drive = with_upper_row({
        {.id = "d.behind", .name = "Look behind", .symbol = "arrow.uturn.backward", .input = I::R3, .x = 0.195, .y = 0.384},
        {.id = "d.horn", .name = "Horn", .symbol = "horn.fill", .input = I::L3, .x = 0.711, .y = 0.848},
        {.id = "d.radio", .name = "Radio", .symbol = "radio.fill", .input = I::Left, .x = 0.257, .y = 0.384},
        {.id = "d.stick", .name = "Steer", .input = I::LeftStick, .x = 0.195, .y = 0.639, .size = 124},
        {.id = "d.lights", .name = "Lights", .symbol = "headlight.high.beam.fill", .input = I::Right, .x = 0.711, .y = 0.657},
        {.id = "d.film", .name = "Film camera", .symbol = "video.fill", .input = I::B, .x = 0.787, .y = 0.384},
        {.id = "d.exit", .name = "Get out", .symbol = "door.left.hand.open", .input = I::Y, .x = 0.874, .y = 0.384},
        {.id = "d.weapons", .name = "Weapons", .symbol = "own.wheel", .input = I::X, .x = 0.711, .y = 0.384},
        {.id = "d.fire", .name = "Fire", .symbol = "own.pistol", .input = I::LB, .x = 0.874, .y = 0.520, .camera = true},
        {.id = "d.handbrake", .name = "Handbrake", .symbol = "parkingsign.brakesignal", .input = I::RB, .x = 0.787, .y = 0.520},
        {.id = "d.brake", .name = "Brake", .symbol = "brakesignal", .input = I::LT, .x = 0.787, .y = 0.752, .size = 76},
        {.id = "d.gas", .name = "Accelerate", .symbol = "pedal.accelerator.fill", .input = I::RT, .x = 0.874, .y = 0.752, .size = 76},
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

TakenLayout taken_layout(const std::vector<ForeignButton>& buttons) {
    static const std::vector<std::pair<const char*, const char*>> walk = {
        {"camera", "camera"}, {"phone", "phone"}, {"map", "map"}, {"pause", "pause"}, {"settings", "menu"}, {"controller", "layout"},
        {"special", "ability"}, {"lookBehind", "behind"}, {"radio", "music"}, {"move", "stick"}, {"weaponWheel", "weapons"}, {"more", "more"},
        {"enter", "enter"}, {"sprint", "run"}, {"jump", "jump"}, {"melee", "hit"}, {"crouch", "crouch"}, {"aim", "aim"}, {"fire", "fire"},
        {"characterWheel", "people"}, {"cover", "cover"}};
    // The film camera is among "more" there.
    static const std::vector<std::pair<const char*, const char*>> drive = {
        {"lookBehind", "d.behind"}, {"horn", "d.horn"}, {"radio", "d.radio"}, {"steer", "d.stick"}, {"lights", "d.lights"}, {"more", "d.film"},
        {"exit", "d.exit"}, {"weaponWheel", "d.weapons"}, {"vehicleFire", "d.fire"}, {"handbrake", "d.handbrake"}, {"brake", "d.brake"}, {"gas", "d.gas"}};
    // Both phones: 956x440 points, of which the sides lose 62 to the camera and the lower edge 21 to the home bar.
    constexpr double kWide = 956, kHigh = 440, kSide = 62, kLow = 21;
    TakenLayout out;
    for (const ForeignButton& f : buttons) {
        const bool driving = f.scene == "car";
        if (!driving && f.scene != "onFoot") continue;
        const auto& names = driving ? drive : walk;
        const auto name = std::find_if(names.begin(), names.end(), [&](const auto& n) { return f.id == n.first; });
        if (name == names.end()) {
            // The upper row is the same for both scenes, and walking has it.
            if (std::none_of(walk.begin(), walk.begin() + 6, [&](const auto& n) { return f.id == n.first; })) out.without.push_back(f.id);
            continue;
        }
        const auto& all = pad_buttons(driving);
        const auto b = std::find_if(all.begin(), all.end(), [&](const PadButton& p) { return p.id == name->second; });
        const bool left = f.from == "bottomLeft" || f.from == "topLeft", right = f.from == "bottomRight" || f.from == "topRight";
        const bool low = f.from == "bottomLeft" || f.from == "bottomRight";
        if (b == all.end() || !(left || right || f.from == "top") || !(f.size > 0)) continue;
        PadPlace p = usual_place(*b);
        p.x = (left ? kSide + f.x : right ? kWide - kSide - f.x : kWide / 2 + f.x) / kWide;
        p.y = (low ? kHigh - kLow - f.y : f.y) / kHigh;
        p.scale = (f.pedal ? f.size * 76 / 136 : f.size) / b->size;
        p.hidden = !f.shown && b->input != I::AppMenu;  // the way back to the settings stays
        out.places.emplace_back(b->id, in_range(p));
    }
    return out;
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
