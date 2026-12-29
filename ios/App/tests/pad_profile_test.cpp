// Host test of PadProfile.cpp: which controller is which, what every button is called on it, and what the title
// receives. It also drives the engine's own element mapping (pad_state_from_elements, the function the GameController
// backend uses) with a DualSense pose, so the table the Controls page shows is checked against the code that decides it.
#include "../PadProfile.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace via::app;
namespace gi = rt::gameinput_mac;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { ++g_checks; const std::string x_ = (a), y_ = (b); if (x_ != y_) { ++g_failed; \
    std::printf("FAIL line %d: %s\n   got:  \"%s\"\n   want: \"%s\"\n", __LINE__, #a, x_.c_str(), y_.c_str()); } } while (0)

int main() {
    // ---- classification: the names iOS reports (vendorName / productCategory)
    CHECK(classify_pad("DualSense Wireless Controller", "DualSense") == PadFamily::DualSense);
    CHECK(classify_pad("DualSense Edge Wireless Controller", "DualSense Edge") == PadFamily::DualSense);
    CHECK(classify_pad("", "DualSense") == PadFamily::DualSense);
    CHECK(classify_pad("DUALSENSE", "") == PadFamily::DualSense);
    CHECK(classify_pad("DUALSHOCK 4 Wireless Controller", "DualShock 4") == PadFamily::DualShock4);
    CHECK(classify_pad("Wireless Controller", "DualShock 4") == PadFamily::DualShock4);
    CHECK(classify_pad("Xbox Wireless Controller", "Xbox One") == PadFamily::Xbox);
    CHECK(classify_pad("Xbox Series X Controller", "") == PadFamily::Xbox);
    CHECK(classify_pad("Pro Controller", "Switch Pro Controller") == PadFamily::SwitchPro);
    CHECK(classify_pad("Joy-Con (L/R)", "") == PadFamily::SwitchPro);
    CHECK(classify_pad("Backbone One", "MFi") == PadFamily::Other);
    CHECK(classify_pad("", "") == PadFamily::Unknown);
    // A DualSense is never mistaken for a DualShock or an Xbox pad even when the other words appear.
    CHECK(classify_pad("DualSense (works like Xbox)", "") == PadFamily::DualSense);
    CHECK(is_playstation(PadFamily::DualSense) && is_playstation(PadFamily::DualShock4));
    CHECK(!is_playstation(PadFamily::Xbox) && !is_playstation(PadFamily::Unknown));
    CHECK_EQ(family_name(PadFamily::DualSense), "DualSense");
    CHECK_EQ(family_name(PadFamily::Unknown), "Unknown");

    // ---- the button table agrees with the engine's bits
    CHECK(kButtonCount == 14);
    CHECK(button_bit(0) == gi::btn::Menu && button_bit(1) == gi::btn::View && button_bit(2) == gi::btn::A);
    CHECK(button_bit(3) == gi::btn::B && button_bit(4) == gi::btn::X && button_bit(5) == gi::btn::Y);
    CHECK(button_bit(6) == gi::btn::Up && button_bit(7) == gi::btn::Down && button_bit(8) == gi::btn::Left);
    CHECK(button_bit(9) == gi::btn::Right && button_bit(10) == gi::btn::LeftShoulder);
    CHECK(button_bit(11) == gi::btn::RightShoulder && button_bit(12) == gi::btn::LeftThumb);
    CHECK(button_bit(13) == gi::btn::RightThumb);
    CHECK(button_bit(-1) == 0 && button_bit(14) == 0);
    uint32_t all = 0;
    for (int i = 0; i < kButtonCount; ++i) all |= button_bit(i);
    CHECK(all == 0x3FFFu);  // fourteen distinct bits, nothing else
    CHECK_EQ(gameinput_button_name(2), "A");
    CHECK_EQ(gameinput_button_name(0), "Menu");
    CHECK_EQ(gameinput_button_name(99), "");

    // ---- every family names every button, and no family repeats a name
    for (PadFamily f : {PadFamily::Unknown, PadFamily::DualSense, PadFamily::DualShock4, PadFamily::Xbox,
                        PadFamily::SwitchPro, PadFamily::Other}) {
        const Labels& l = labels_for(f);
        std::set<std::string> seen;
        for (int i = 0; i < kButtonCount; ++i) {
            CHECK(l.button[i] && *l.button[i]);
            seen.insert(l.button[i]);
        }
        seen.insert(l.left_trigger);
        seen.insert(l.right_trigger);
        CHECK(seen.size() == static_cast<size_t>(kButtonCount) + 2);
        CHECK(!mapping_rows(f).empty());
    }

    // ---- DualSense names, as printed on the controller
    {
        const Labels& l = labels_for(PadFamily::DualSense);
        CHECK_EQ(l.button[2], "Cross");
        CHECK_EQ(l.button[3], "Circle");
        CHECK_EQ(l.button[4], "Square");
        CHECK_EQ(l.button[5], "Triangle");
        CHECK_EQ(l.button[10], "L1");
        CHECK_EQ(l.button[11], "R1");
        CHECK_EQ(l.button[12], "L3");
        CHECK_EQ(l.button[13], "R3");
        CHECK_EQ(l.button[0], "Options");
        CHECK_EQ(l.button[1], "Create");
        CHECK_EQ(l.left_trigger, "L2");
        CHECK_EQ(l.right_trigger, "R2");
        CHECK_EQ(labels_for(PadFamily::DualShock4).button[1], "Share");  // the DualShock 4 has no Create button
        CHECK_EQ(labels_for(PadFamily::Xbox).button[2], "A");
        CHECK_EQ(labels_for(PadFamily::Xbox).left_trigger, "LT");
    }

    // ---- the mapping table the Controls page shows
    {
        const auto rows = mapping_rows(PadFamily::DualSense);
        CHECK(rows.size() == 13);
        auto title_of = [&](const char* physical) {
            for (const auto& r : rows)
                if (r.physical == physical) return r.title;
            return std::string("(missing)");
        };
        CHECK_EQ(title_of("Cross"), "A");
        CHECK_EQ(title_of("Circle"), "B");
        CHECK_EQ(title_of("Square"), "X");
        CHECK_EQ(title_of("Triangle"), "Y");
        CHECK_EQ(title_of("L1"), "LB");
        CHECK_EQ(title_of("R1"), "RB");
        CHECK_EQ(title_of("L2"), "LT");
        CHECK_EQ(title_of("R2"), "RT");
        CHECK_EQ(title_of("L3"), "LS");
        CHECK_EQ(title_of("R3"), "RS");
        CHECK_EQ(title_of("Options"), "Menu");
        CHECK_EQ(title_of("Create"), "View");
        CHECK_EQ(title_of("D-pad"), "D-pad");
        const auto xbox = mapping_rows(PadFamily::Xbox);
        CHECK(xbox.size() == rows.size());
        for (const auto& r : xbox) CHECK(r.physical == r.title);  // an Xbox pad is the title's own layout: nothing is renamed
    }

    // ---- what the title never receives
    {
        const auto ds = not_sent_to_title(PadFamily::DualSense);
        auto has = [](const std::vector<std::string>& v, const char* s) {
            for (const auto& x : v)
                if (x == s) return true;
            return false;
        };
        CHECK(has(ds, "PS button") && has(ds, "Touchpad click"));
        CHECK(has(not_sent_to_title(PadFamily::Xbox), "Xbox button"));
        CHECK(not_sent_to_title(PadFamily::Other).empty());
    }

    // ---- the engine's mapping with a DualSense pose: what the Controls page shows is what the title gets
    {
        gi::PadElements e;
        e.a = true;                 // Cross
        e.right_shoulder = true;    // R1
        e.menu = true;              // Options
        e.options = true;           // Create
        e.right_trigger = 0.714f;   // R2
        e.lx = 0.35f;
        e.ly = 0.62f;
        e.up = true;
        const PadState s = gi::pad_state_from_elements(e);
        CHECK(s.buttons == (gi::btn::A | gi::btn::RightShoulder | gi::btn::Menu | gi::btn::View | gi::btn::Up));
        CHECK_EQ(describe_pressed(s, PadFamily::DualSense), "Options, Create, Cross, D-pad up, R1, R2 71%");
        CHECK_EQ(describe_pressed(s, PadFamily::Xbox), "Menu, View, A, D-pad up, RB, RT 71%");
        CHECK_EQ(stick_text(s.lx, s.ly), "+0.35 +0.62");
    }
    CHECK_EQ(describe_pressed(PadState{}, PadFamily::DualSense), "nothing pressed");
    {
        PadState s;
        s.lt = 0.04f;  // under the 5 % threshold: not shown
        s.rt = 2.0f;   // out of range is clamped for display
        CHECK_EQ(describe_pressed(s, PadFamily::DualSense), "R2 100%");
    }
    CHECK_EQ(stick_text(-0.001f, 0.0f), "+0.00 +0.00");
    CHECK_EQ(stick_text(-1.0f, 1.0f), "-1.00 +1.00");

    // ---- battery text
    CHECK_EQ(battery_text(0.82f, 1), "82% (discharging)");
    CHECK_EQ(battery_text(1.0f, 2), "100% (full)");
    CHECK_EQ(battery_text(0.5f, 3), "50% (charging)");
    CHECK_EQ(battery_text(0.5f, -1), "50%");
    CHECK_EQ(battery_text(-1.0f, -1), "unknown");
    CHECK_EQ(battery_text(NAN, 3), "unknown (charging)");
    CHECK_EQ(battery_text(7.0f, 1), "100% (discharging)");

    // ---- the on-screen controls reach GameInput with the right bits (TouchControlsView.h order)
    {
        using namespace touch_bit;
        const struct { uint32_t touch; uint32_t gameinput; } map[] = {
            {A, gi::btn::A},         {B, gi::btn::B},         {X, gi::btn::X},           {Y, gi::btn::Y},
            {LB, gi::btn::LeftShoulder}, {RB, gi::btn::RightShoulder}, {Start, gi::btn::Menu}, {Back, gi::btn::View},
            {L3, gi::btn::LeftThumb}, {R3, gi::btn::RightThumb},   {Up, gi::btn::Up},     {Down, gi::btn::Down},
            {Left, gi::btn::Left}, {Right, gi::btn::Right}};
        uint32_t seen = 0;
        for (const auto& m : map) {
            TouchState t;
            t.buttons = m.touch;
            const PadState g = pad_state_from_touch(t);
            CHECK(g.buttons == m.gameinput);  // one touch bit, exactly one GameInput bit
            seen |= g.buttons;
        }
        CHECK(seen == (gi::btn::A | gi::btn::B | gi::btn::X | gi::btn::Y | gi::btn::LeftShoulder | gi::btn::RightShoulder |
                       gi::btn::Menu | gi::btn::View | gi::btn::LeftThumb | gi::btn::RightThumb | gi::btn::Up | gi::btn::Down |
                       gi::btn::Left | gi::btn::Right));
        TouchState all;
        all.buttons = 0x3FFFu;
        CHECK(pad_state_from_touch(all).buttons == seen);
        TouchState none;
        CHECK(pad_state_from_touch(none).buttons == 0);
        TouchState unknown_bits;
        unknown_bits.buttons = 0xFFFFC000u;  // bits the layout does not have
        CHECK(pad_state_from_touch(unknown_bits).buttons == 0);

        TouchState axes;
        axes.lx = -0.5f, axes.ly = 0.25f, axes.rx = 2.0f, axes.ry = -3.0f, axes.lt = 0.4f, axes.rt = 1.5f;
        const PadState g = pad_state_from_touch(axes);
        CHECK(g.lx == -0.5f && g.ly == 0.25f);   // up stays positive
        CHECK(g.rx == 1.0f && g.ry == -1.0f);    // clamped
        CHECK(g.lt == 0.4f && g.rt == 1.0f);
        TouchState bad;
        bad.lx = NAN, bad.ry = INFINITY, bad.lt = -0.2f;
        const PadState h = pad_state_from_touch(bad);
        CHECK(h.lx == 0.0f && h.ry == 0.0f && h.lt == 0.0f);  // NaN, inf and negatives never reach the title
    }

    std::printf("pad_profile_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
