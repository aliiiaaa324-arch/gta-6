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

    std::printf("pad_layout_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
