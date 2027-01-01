// The frame-rate floor of the frame pacer (PORTBETA_TARGET_FPS in the shim, FramePacer::set_min_period_us), on a clock that only moves when
// the test says so: nothing here sleeps and nothing depends on the machine's speed. Each check counts the frame tokens an origin wait
// hands out in one second of that clock, which is the frame rate the title is given; the waits poll (timeout 0) so one thread does it all.
//
// What this proves: the pacer never hands out frames faster than the floor, whatever interval the title asks for, and a title that
// asks for a longer interval keeps it; a period that is chosen for the title (steady_rate.h) replaces its own. What it does not: that a slow frame gets faster (it cannot), or what a phone's display does.
#include "frame_pacer.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

using namespace leonida;

namespace {

int g_checks = 0;
int g_failed = 0;

void check_equal(std::uint64_t got, std::uint64_t want, const char* what) {
    ++g_checks;
    if (got != want) {
        ++g_failed;
        std::printf("FAIL: %s (got %llu, wanted %llu)\n", what, static_cast<unsigned long long>(got),
                    static_cast<unsigned long long>(want));
    }
}

constexpr std::uint64_t kSecond = 1000000;
constexpr std::uint64_t kStep = 500;  // the clock moves 0.5 ms between two polls

struct Rig {
    ManualFrameClock clock;
    FramePacer pacer{clock};

    // The title's own calls: SetFrameIntervalX, then ScheduleFrameEventX for the origin event.
    void title_asks(std::uint32_t period_us, std::uint32_t latency = 1) {
        check_equal(static_cast<std::uint32_t>(pacer.set_frame_interval(period_us, latency, 0)), 0, "SetFrameIntervalX accepted");
        check_equal(static_cast<std::uint32_t>(pacer.schedule_frame_event(frame_event_origin, 0, 0)), 0, "origin event scheduled");
    }

    // Frame tokens handed out while the clock moves by `window_us`. One poll takes at most one token (a frame per wait). No frame is
    // presented, so the latency throttle never holds one back: what limits the count is the grid alone.
    unsigned tokens_in(std::uint64_t window_us) {
        unsigned n = 0;
        for (std::uint64_t t = 0; t < window_us; t += kStep) {
            clock.advance_us(kStep);
            std::uint64_t token = 0;
            if (pacer.wait_frame_event(frame_event_origin, 0, 0, &token) == pacer_hr::ok) ++n;
        }
        return n;
    }
};

void text_to_period() {
    check_equal(period_for_target_fps("30"), 33333, "\"30\" -> 33333 us");
    check_equal(period_for_target_fps("60"), 16666, "\"60\" -> 16666 us");
    check_equal(period_for_target_fps("120"), 8333, "\"120\" -> 8333 us");
    check_equal(period_for_target_fps("15"), 66666, "\"15\" is the lowest accepted");
    check_equal(period_for_target_fps("240"), 4166, "\"240\" is the highest accepted");
    check_equal(period_for_target_fps("030"), 33333, "leading zeros are digits");
    check_equal(period_for_target_fps("14"), 0, "\"14\" is below the range: ignored");
    check_equal(period_for_target_fps("241"), 0, "\"241\" is above the range: ignored");
    check_equal(period_for_target_fps("0"), 0, "\"0\" means no setting");
    check_equal(period_for_target_fps(""), 0, "empty text: ignored");
    check_equal(period_for_target_fps(nullptr), 0, "no text: ignored");
    check_equal(period_for_target_fps("30.5"), 0, "a fraction is not a whole number");
    check_equal(period_for_target_fps("30."), 0, "a trailing dot is refused");
    check_equal(period_for_target_fps("3.0"), 0, "a decimal point is refused even when the value would be whole");
    check_equal(period_for_target_fps(" 30"), 0, "a space is refused");
    check_equal(period_for_target_fps("30 "), 0, "a trailing space is refused");
    check_equal(period_for_target_fps("+30"), 0, "a sign is refused");
    check_equal(period_for_target_fps("-30"), 0, "a minus sign is refused");
    check_equal(period_for_target_fps("3 0"), 0, "a space inside is refused");
    check_equal(period_for_target_fps("30fps"), 0, "letters are refused");
    check_equal(period_for_target_fps("99999999999999999999"), 0, "a huge number is refused without overflowing");
}

void no_floor_is_the_titles_rate() {
    Rig r;
    check_equal(r.pacer.min_period_us(), 0, "no floor to begin with");
    r.title_asks(16666);
    check_equal(r.pacer.period_us(), 16666, "the title's interval is the period");
    check_equal(r.tokens_in(kSecond), 60, "no floor: 60 frames in a second at 16666 us");
}

void floor_before_the_title_asks() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    check_equal(r.pacer.min_period_us(), 33333, "the floor is stored");
    r.title_asks(16666);
    check_equal(r.pacer.period_us(), 33333, "a title asking for 60 fps gets the floor's period");
    check_equal(r.tokens_in(kSecond), 30, "floor 30 fps: 30 frames in a second although the title asked for 60");
    check_equal(r.pacer.pacing_summary().target_interval_us, 33333, "the pacing summary's target is the floor's period");
}

void floor_after_the_title_asked() {
    Rig r;
    r.title_asks(16666);
    check_equal(r.tokens_in(kSecond), 60, "before the floor: 60 frames in a second");
    r.pacer.set_min_period_us(33333);
    check_equal(r.pacer.period_us(), 33333, "a floor set later re-bases the grid at once");
    check_equal(r.tokens_in(kSecond), 30, "after the floor: 30 frames in a second");
}

void floor_does_not_shorten_a_longer_interval() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.title_asks(50000);
    check_equal(r.pacer.period_us(), 50000, "a title that asks for 20 fps keeps its own, longer period");
    check_equal(r.tokens_in(kSecond), 20, "20 frames in a second: the floor only limits from above");
}

void floor_with_a_title_that_asks_for_50() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.title_asks(20000);
    check_equal(r.pacer.period_us(), 33333, "50 fps is above 30: held to the floor");
    check_equal(r.tokens_in(kSecond), 30, "30 frames in a second");
}

void a_floor_set_later_does_not_touch_a_longer_period() {
    Rig r;
    r.title_asks(50000);
    r.pacer.set_min_period_us(33333);
    check_equal(r.pacer.period_us(), 50000, "an interval already longer than the floor stays as it is");
    check_equal(r.tokens_in(kSecond), 20, "20 frames in a second");
}

void taking_the_floor_away() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.title_asks(16666);
    check_equal(r.pacer.period_us(), 33333, "held to the floor");
    r.pacer.set_min_period_us(0);
    check_equal(r.pacer.min_period_us(), 0, "the floor is gone");
    check_equal(r.pacer.period_us(), 16666, "the title's own interval counts again at once");
    check_equal(r.tokens_in(kSecond), 60, "60 frames in a second again");
}

void changing_the_floor_while_the_title_runs() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.title_asks(16666);
    check_equal(r.tokens_in(kSecond), 30, "limit 30");
    r.pacer.set_min_period_us(16666);
    check_equal(r.tokens_in(kSecond), 60, "limit 60, without the title asking for its interval again");
    r.pacer.set_min_period_us(33333);
    check_equal(r.tokens_in(kSecond), 30, "limit 30 again");
    r.pacer.set_uncapped(true);
    check_equal(r.tokens_in(kSecond), kSecond / kStep, "no limit: a frame per wait");
    r.pacer.set_uncapped(false);
    check_equal(r.tokens_in(kSecond), 31, "limit 30 once more: the first wait finds an origin that has passed and returns at once");
    check_equal(r.tokens_in(kSecond), 30, "and then 30 a second");
}

void floor_survives_suspend() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.title_asks(16666);
    r.pacer.suspend();
    check_equal(static_cast<std::uint32_t>(r.pacer.set_frame_interval(16666, 1, 0)), static_cast<std::uint32_t>(pacer_hr::invalid_state),
                "suspended: SetFrameIntervalX is refused as before");
    r.pacer.set_min_period_us(33333);  // while suspended nothing is re-based (the registration is gone)
    r.pacer.resume();
    check_equal(r.pacer.min_period_us(), 33333, "the floor is still there after resume");
    r.title_asks(16666);
    check_equal(r.pacer.period_us(), 33333, "the title registers again and is held to the floor again");
    check_equal(r.tokens_in(kSecond), 30, "30 frames in a second after resume");
}

void zero_interval_is_still_refused() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    check_equal(static_cast<std::uint32_t>(r.pacer.set_frame_interval(0, 1, 0)), static_cast<std::uint32_t>(pacer_hr::invalid_arg),
                "an interval of 0 is still an invalid argument, whatever the floor");
    check_equal(r.pacer.period_us(), 0, "and nothing is registered");
}

void floor_keeps_the_latency_the_title_asked_for() {
    // The title says how many frames may be in flight (SetFrameIntervalX's latency); the floor changes the period only. Two frames queued
    // inside one period (a presented frame and a blank one) leave one of them waiting for its vblank when the next origin comes: latency 1
    // holds the next frame back until it is shown, latency 2 lets it start.
    for (const std::uint32_t latency : {1u, 2u}) {
        Rig r;
        r.pacer.set_min_period_us(33333);
        r.title_asks(16666, latency);
        r.clock.advance_us(33333);  // origin 1
        std::uint64_t token = 0;
        check_equal(static_cast<std::uint32_t>(r.pacer.wait_frame_event(frame_event_origin, 0, 0, &token)), 0, "first frame started");
        r.clock.advance_us(1);
        r.pacer.commit_present_token(token, 1);  // shown at the vblank of origin 2 (66666)
        r.pacer.note_untokened_present();        // a second one in the same period: one period later (99999)
        r.clock.advance_us(33333 - 1);           // origin 2
        check_equal(r.pacer.frames_in_flight(), 1, "one frame is still waiting for its vblank when origin 2 comes");
        const std::int32_t answer = r.pacer.wait_frame_event(frame_event_origin, 0, 0, &token);
        if (latency == 1) {
            check_equal(static_cast<std::uint32_t>(answer), static_cast<std::uint32_t>(pacer_hr::timeout),
                        "latency 1: the next frame is held back while one is waiting");
            r.clock.advance_us(33333);  // the waiting frame is shown at 99999
            check_equal(static_cast<std::uint32_t>(r.pacer.wait_frame_event(frame_event_origin, 0, 0, &token)), 0,
                        "latency 1: released once the frame was shown");
        } else {
            check_equal(static_cast<std::uint32_t>(answer), 0, "latency 2: the next frame starts at once");
        }
    }
}

void the_setting_as_the_shim_applies_it() {
    {
        Rig r;
        bool ignored = true;
        check_equal(apply_target_fps(r.pacer, "30", &ignored), 33333, "\"30\": the floor is 33333 us");
        check_equal(ignored ? 1u : 0u, 0, "and it is not reported as ignored");
        check_equal(r.pacer.min_period_us(), 33333, "the pacer has the floor");
        r.title_asks(16666);
        check_equal(r.tokens_in(kSecond), 30, "the app's default of 30: 30 frames in a second whatever the title asks");
    }
    {
        Rig r;
        check_equal(apply_target_fps(r.pacer, "60"), 16666, "\"60\": the floor is 16666 us");
        r.title_asks(33333);
        check_equal(r.pacer.period_us(), 33333, "60 is an upper limit: a title that asks for 30 keeps 30");
        check_equal(r.tokens_in(kSecond), 30, "30 frames in a second");
    }
    {
        Rig r;
        r.title_asks(16666);
        check_equal(apply_target_fps(r.pacer, "60"), 16666, "\"60\" after the title asked for 60");
        check_equal(r.pacer.period_us(), 16666, "60 changes nothing for a title that asks for 60");
        check_equal(r.tokens_in(kSecond), 60, "60 frames in a second");
    }
    for (const char* text : {"abc", "7", "999", "30.5", "-30", "30fps", " 30"}) {
        Rig r;
        bool ignored = false;
        check_equal(apply_target_fps(r.pacer, text, &ignored), 0, text);
        check_equal(ignored ? 1u : 0u, 1, "a text that is not a whole number from 15 to 240 is reported as ignored");
        check_equal(r.pacer.min_period_us(), 0, "and no floor is set");
    }
    for (const char* text : {static_cast<const char*>(nullptr), ""}) {
        Rig r;
        bool ignored = true;
        check_equal(apply_target_fps(r.pacer, text, &ignored), 0, "not set or empty: nothing applied");
        check_equal(ignored ? 1u : 0u, 0, "and nothing to report");
        check_equal(r.pacer.min_period_us(), 0, "no floor");
    }
}

void uncapped_still_wins() {
    Rig r;
    r.pacer.set_min_period_us(33333);
    r.pacer.set_uncapped(true);
    r.title_asks(16666);
    check_equal(r.tokens_in(kSecond), kSecond / kStep, "LEONIDA_PRESENT_UNCAP: a frame per wait, the floor does not apply");
}

void a_chosen_period() {
    Rig r;
    r.title_asks(33333);
    r.pacer.set_chosen_period_us(16666);
    check_equal(r.pacer.period_us(), 16666, "shorter than what the title asked for");
    check_equal(r.tokens_in(kSecond), 60, "60 frames in a second for a title that asks for 30");
    check_equal(static_cast<std::uint32_t>(r.pacer.schedule_frame_event(frame_event_origin, 20000, 0)), 0,
                "an offset the title's own period has room for is taken");
    check_equal(static_cast<std::uint32_t>(r.pacer.schedule_frame_event(frame_event_origin, 33333, 0)),
                static_cast<std::uint32_t>(pacer_hr::invalid_arg), "one it has no room for is not");
    r.pacer.set_chosen_period_us(41666);
    r.title_asks(33333);
    check_equal(r.pacer.period_us(), 41666, "longer; it stays when the title asks again");
    check_equal(r.tokens_in(kSecond), 24, "24 frames in a second");
    r.pacer.set_min_period_us(66666);
    check_equal(r.pacer.period_us(), 41666, "and whatever the floor is");
    r.pacer.set_min_period_us(0);
    r.pacer.set_chosen_period_us(0);
    check_equal(r.pacer.period_us(), 33333, "taken back: as the title asked");
    Rig before;
    before.pacer.set_chosen_period_us(25000);
    before.title_asks(33333);
    check_equal(before.tokens_in(kSecond), 40, "chosen before the title asks: 40 frames in a second");
}

// A title that waits for its turn, needs `need_us` and presents: the pictures the display shows in ten seconds, and the shortest time
// between two of them. The needs are taken in turn.
struct Shown {
    unsigned pictures = 0;
    std::uint64_t shortest = ~0ull;
};
Shown shown(std::uint32_t limit_us, std::uint32_t refresh_us, std::uint32_t latency, std::initializer_list<std::uint64_t> needs) {
    Rig r;
    r.pacer.set_min_period_us(limit_us);
    r.pacer.set_refresh_us(refresh_us);
    r.title_asks(16666, latency);
    Shown out;
    std::uint64_t token = 0, ready = 0, last = 0;
    std::size_t frame = 0;
    unsigned waiting = 0;
    for (std::uint64_t now = kStep; now <= 10 * kSecond; now += kStep) {
        r.clock.advance_us(kStep);
        const unsigned left = r.pacer.frames_in_flight();
        for (; waiting > left; --waiting, ++out.pictures) {
            if (out.pictures) out.shortest = std::min(out.shortest, now - last);
            last = now;
        }
        if (!token && r.pacer.wait_frame_event(frame_event_origin, 0, 0, &token) == pacer_hr::ok) ready = now + needs.begin()[frame++ % needs.size()];
        else if (token && now >= ready) {
            r.pacer.commit_present_token(token, 1);
            waiting = r.pacer.frames_in_flight();
            token = 0;
        }
    }
    return out;
}

void a_late_frame_loses_a_refresh_and_not_a_turn() {
    const auto about = [](unsigned got, unsigned want, const char* what) { check_equal(got + 2 >= want && got <= want + 2 ? want : got, want, what); };
    about(shown(50000, 0, 1, {60000}).pictures, 100, "limit 20, 60 ms a frame, display not known: two turns each, 10 a second");
    about(shown(50000, 16667, 1, {60000}).pictures, 150, "limit 20, 60 ms a frame: four refreshes of 60 Hz each, 15 a second");
    about(shown(50000, 8333, 1, {60000}).pictures, 149, "limit 20, 60 ms a frame at 120 Hz: 15 a second");
    about(shown(33333, 8333, 1, {40000}).pictures, 240, "limit 30, 40 ms a frame at 120 Hz: 24 a second and not 15");
    about(shown(66666, 16667, 1, {70000}).pictures, 120, "limit 15, 70 ms a frame: 12 a second and not 7.5");
    for (const std::uint32_t latency : {1u, 2u}) {
        about(shown(50000, 16667, latency, {30000}).pictures, 199, "limit 20, 30 ms a frame: 20 a second, no more");
        const Shown mixed = shown(50000, 16667, latency, {20000, 20000, 65000, 30000, 55000});
        check_equal(mixed.shortest + 2 * kStep >= 50000, 1, "pictures never come faster than the limit, late ones between them or not");
        check_equal(mixed.pictures >= 165 && mixed.pictures <= 200, 1, "one late now and then costs its refreshes only");
    }
}

}  // namespace

int main() {
    text_to_period();
    no_floor_is_the_titles_rate();
    floor_before_the_title_asks();
    floor_after_the_title_asked();
    floor_does_not_shorten_a_longer_interval();
    floor_with_a_title_that_asks_for_50();
    a_floor_set_later_does_not_touch_a_longer_period();
    taking_the_floor_away();
    changing_the_floor_while_the_title_runs();
    floor_survives_suspend();
    zero_interval_is_still_refused();
    floor_keeps_the_latency_the_title_asked_for();
    the_setting_as_the_shim_applies_it();
    uncapped_still_wins();
    a_chosen_period();
    a_late_frame_loses_a_refresh_and_not_a_turn();
    std::printf("frame_pacer_cap_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
