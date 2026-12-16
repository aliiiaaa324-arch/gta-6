// iOS counterpart of gdk_platform_darwin.cpp: the title's display-timeout deferral (XDisplay... "keep the screen on")
// is UIApplication.idleTimerDisabled, which is main-thread only and a single switch, so the live handles are counted
// and the switch is on while at least one is held.
#include "gdk_platform.h"

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#include <mutex>
#include <unordered_set>

namespace rt::gdk {

namespace {
std::mutex g_mutex;
std::unordered_set<void*> g_live;

void apply_on_main(bool keep_awake) {
    dispatch_async(dispatch_get_main_queue(), ^{
        [UIApplication sharedApplication].idleTimerDisabled = keep_awake ? YES : NO;
    });
}
}  // namespace

void* display_deferral_acquire() {
    auto* token = new char;
    bool first;
    {
        std::lock_guard lock(g_mutex);
        first = g_live.empty();
        g_live.insert(token);
    }
    if (first) apply_on_main(true);
    return token;
}

void display_deferral_release(void* handle) {
    bool last;
    {
        std::lock_guard lock(g_mutex);
        if (g_live.erase(handle) == 0) return;
        last = g_live.empty();
    }
    if (last) apply_on_main(false);
    delete static_cast<char*>(handle);
}

}  // namespace rt::gdk
