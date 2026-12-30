// Host test of PadLayout.cpp: every button has a place on the screen of its own and an input, and what is stored of it comes back.
#include "../PadLayout.h"

#include <cmath>
#include <cstdio>
#include <set>

#include "../PadProfile.h"

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    std::set<std::string> ids;
    for (const bool driving : {false, true}) {
        const auto& all = pad_buttons(driving);
        std::set<PadInput> inputs;
        for (size_t i = 0; i < all.size(); ++i) {
            const PadButton& b = all[i];
            CHECK(b.stays ? driving == !ids.insert(b.id).second : ids.insert(b.id).second);
            CHECK(!b.name.empty() && (b.symbol.empty() == (b.input == PadInput::LeftStick)));
            inputs.insert(b.input);
            for (size_t k = 0; k < i; ++k) {  // none over another, on the target phones' screen
                const double dx = std::abs(b.x - all[k].x) * 956, dy = std::abs(b.y - all[k].y) * 440, room = (b.size + all[k].size) / 2;
                CHECK(dx >= room || dy >= room);
            }
            CHECK(b.x * 956 > 62 && (1 - b.x) * 956 > 62 && b.y * 440 - b.size / 2 > 0 && (1 - b.y) * 440 - b.size / 2 > 20);
        }
        for (const PadInput need : {PadInput::LeftStick, PadInput::A, PadInput::B, PadInput::X, PadInput::Y, PadInput::LB, PadInput::RB, PadInput::LT, PadInput::RT,
                                    PadInput::Menu, PadInput::View, PadInput::AppMenu, PadInput::NextLayout})
            CHECK(inputs.count(need) || (driving && need == PadInput::A));
    }

    uint32_t bits = 0;
    for (const PadInput i : choosable_inputs()) {
        CHECK(!input_name(i).empty());
        CHECK((input_bits(i) != 0) == (i != PadInput::LT && i != PadInput::RT));
        bits |= input_bits(i);
    }
    CHECK(bits == 0x3FFFu);

    for (const PadButton& b : pad_buttons(false)) {
        PadPlace p = usual_place(b);
        p.scale = 1.35, p.hidden = true;
        const auto back = place_of(text_of(p));
        CHECK(back && std::abs(back->x - b.x) < 1e-4 && std::abs(back->y - b.y) < 1e-4 && std::abs(back->scale - 1.35) < 1e-9 && back->hidden && back->input == b.input);
    }
    CHECK(!place_of("") && !place_of("1 2 3") && !place_of("a b c d e"));
    const auto far = place_of("99999 -5 100000 0 77");
    CHECK(far && far->x == 0.98 && far->y == 0.04 && far->scale == kMostPadScale && far->input == PadInput::None);
    CHECK(in_range({NAN, INFINITY, NAN, false, PadInput::A}).x == 0.5);

    // A layout of BareMetal VI's launcher.
    std::vector<ForeignButton> file = {
        {"onFoot", "move", "bottomLeft", 136.5, 142, 124, true, false}, {"onFoot", "fire", "bottomRight", 58, 118, 76, true, false},
        {"onFoot", "aim", "bottomRight", 142, 118, 76, true, false}, {"onFoot", "jump", "bottomRight", 142, 190, 52, true, false},
        {"onFoot", "melee", "bottomRight", 58, 190, 52, true, false}, {"onFoot", "cover", "bottomRight", 142, 46, 52, true, false},
        {"onFoot", "crouch", "bottomRight", 214, 118, 52, true, false}, {"onFoot", "sprint", "bottomRight", 214, 190, 52, true, false},
        {"onFoot", "enter", "bottomRight", 58, 250, 52, true, false}, {"onFoot", "weaponWheel", "bottomRight", 214, 250, 52, true, false},
        {"onFoot", "characterWheel", "bottomRight", 214, 46, 52, true, false}, {"onFoot", "special", "bottomLeft", 64, 250, 52, true, false},
        {"onFoot", "lookBehind", "bottomLeft", 124, 250, 52, true, false}, {"onFoot", "radio", "bottomLeft", 184, 250, 52, true, false},
        {"onFoot", "more", "bottomRight", 142, 250, 52, true, false}, {"onFoot", "camera", "top", -135, 31, 46, true, false},
        {"onFoot", "phone", "top", -81, 31, 46, true, false}, {"onFoot", "map", "top", -27, 31, 46, true, false},
        {"onFoot", "pause", "top", 27, 31, 46, true, false}, {"onFoot", "settings", "top", 81, 31, 46, true, false},
        {"onFoot", "controller", "top", 135, 31, 46, true, false}, {"car", "steer", "bottomLeft", 124, 138, 124, true, false},
        {"car", "gas", "bottomRight", 58, 88, 136, true, true}, {"car", "brake", "bottomRight", 142, 88, 136, true, true},
        {"car", "handbrake", "bottomRight", 142, 190, 52, true, false}, {"car", "vehicleFire", "bottomRight", 58, 190, 52, true, false},
        {"car", "horn", "bottomRight", 214, 46, 52, true, false}, {"car", "lights", "bottomRight", 214, 130, 52, true, false},
        {"car", "exit", "bottomRight", 58, 250, 52, true, false}, {"car", "weaponWheel", "bottomRight", 214, 250, 52, true, false},
        {"car", "characterWheel", "bottomRight", 214, 190, 52, true, false}, {"car", "special", "bottomLeft", 64, 250, 52, true, false},
        {"car", "lookBehind", "bottomLeft", 124, 250, 52, true, false}, {"car", "radio", "bottomLeft", 184, 250, 52, true, false},
        {"car", "more", "bottomRight", 142, 250, 52, true, false}, {"car", "camera", "top", -135, 31, 46, true, false},
        {"car", "phone", "top", -81, 31, 46, true, false}, {"car", "map", "top", -27, 31, 46, true, false},
        {"car", "pause", "top", 27, 31, 46, true, false}, {"car", "settings", "top", 81, 31, 46, true, false},
        {"car", "controller", "top", 135, 31, 46, true, false}, {"car", "steerArrows", "bottomLeft", 118, 104, 190, true, false},
    };
    TakenLayout taken = taken_layout(file);
    CHECK(taken.places.size() == pad_buttons(false).size() + pad_buttons(true).size() - 6);  // the upper row once
    CHECK(taken.without == (std::vector<std::string>{"characterWheel", "special", "steerArrows"}));
    for (const bool driving : {false, true}) {
        struct Seen { double x, y, size; };
        std::vector<Seen> seen;
        for (const PadButton& b : pad_buttons(driving))
            for (const auto& [id, p] : taken.places)
                if (id == b.id) {
                    CHECK(!p.hidden && p.input == b.input && std::abs(p.x - b.x) < 0.001 && std::abs(p.y - b.y) < 0.002 && std::abs(p.scale - 1) < 0.02);  // the usual one is this
                    seen.push_back({p.x * 956, p.y * 440, p.scale * b.size});
                }
        CHECK(seen.size() == pad_buttons(driving).size());
        for (size_t i = 0; i < seen.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                CHECK(std::abs(seen[i].x - seen[k].x) >= (seen[i].size + seen[k].size) / 2 || std::abs(seen[i].y - seen[k].y) >= (seen[i].size + seen[k].size) / 2);
    }
    taken = taken_layout({{"onFoot", "fire", "bottomRight", 158, 118, 152, false}, {"onFoot", "settings", "top", 0, 31, 46, false}, {"heli", "fly", "bottomLeft", 1, 1, 1},
                          {"onFoot", "aim", "nowhere", 1, 1, 50}, {"onFoot", "jump", "top", NAN, 31, 50}, {"onFoot", "run", "top", 1, 1, 0}});
    CHECK(taken.places.size() == 3 && taken.places[0].first == "fire" && taken.places[0].second.hidden && std::abs(taken.places[0].second.x - 736.0 / 956) < 1e-9);
    CHECK(taken.places.size() == 3 && std::abs(taken.places[0].second.y - 301.0 / 440) < 1e-9 && taken.places[0].second.scale > 1.9);
    CHECK(taken.places.size() == 3 && !taken.places[1].second.hidden && taken.places[2].second.x == 0.5);

    std::printf("pad_layout_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
