// iOS: the one built-in screen, read from UIScreen (display_info.cpp is the CoreGraphics version for macOS).
#import <UIKit/UIKit.h>

#include <algorithm>
#include <cstdio>

#include "display_info.h"

namespace rthost {
namespace {

struct Screen {
    std::uint32_t width = 0, height = 0, hz = 60;
    bool valid = false;
};

Screen read_screen() {
    Screen s;
    // nativeBounds is always portrait on iPhone; the title renders landscape.
    const CGRect px = UIScreen.mainScreen.nativeBounds;
    s.width = std::uint32_t(std::max(px.size.width, px.size.height));
    s.height = std::uint32_t(std::min(px.size.width, px.size.height));
    const NSInteger hz = UIScreen.mainScreen.maximumFramesPerSecond;
    s.hz = hz >= 1 ? std::uint32_t(hz) : 60;
    s.valid = s.width && s.height;
    return s;
}

// UIKit wants the main thread. The engine asks from its own threads, so hop to the main queue; the wait is bounded so a
// blocked main thread cannot hang the engine (the answer is then the last good one, or "no display").
Screen screen() {
    static Screen cached;
    static dispatch_once_t once;
    if ([NSThread isMainThread]) {
        cached = read_screen();
        return cached;
    }
    dispatch_once(&once, ^{
        __block Screen got;
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        dispatch_async(dispatch_get_main_queue(), ^{
            got = read_screen();
            dispatch_semaphore_signal(done);
        });
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC)) == 0) cached = got;
        else std::fprintf(stderr, "[rt] display_info: the main thread did not answer in 3 s; no display reported\n");
    });
    return cached;
}

constexpr std::uint32_t kScreenId = 1;  // HMONITOR on iOS is this fixed value

}  // namespace

std::vector<Display> displays() {
    std::vector<Display> out;
    const Screen s = screen();
    if (!s.valid) return out;
    Display d;
    d.id = kScreenId;
    d.primary = true;
    d.width = s.width;
    d.height = s.height;
    d.refresh_hz = s.hz;
    out.push_back(d);
    return out;
}

std::vector<std::array<std::uint32_t, 3>> display_modes(std::uint32_t id) {
    std::vector<std::array<std::uint32_t, 3>> out;
    const Screen s = screen();
    if (!s.valid || id != kScreenId) return out;
    // The panel runs at its maximum rate or at the halves iOS grants a CADisplayLink (120 -> 60 -> 30).
    for (std::uint32_t hz = s.hz; hz >= 30; hz /= 2) out.push_back({s.width, s.height, hz});
    return out;
}

std::uint32_t display_of_window(const void*) { return kScreenId; }

}  // namespace rthost
