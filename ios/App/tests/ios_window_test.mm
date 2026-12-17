// Test of d3d12_vulkan/platform/ios_window.mm, the windows the engine's title gets on iOS. It runs in the iOS Simulator (UIKit and a
// Metal device are needed); the main thread services the main queue like the app's, and a second thread plays the title's thread.
//
// What it checks: a hidden window is a layer any thread may make; a visible window made on the title's thread adopts the layer the
// app handed over (gta6rt_ios_set_render_layer) without waiting for the main queue, once at a time; with no layer the call asks the
// main queue, gives a bare layer when there is no screen, and gives up after the wait instead of hanging; a call on the main thread
// never waits for itself; the registry holds up under several threads. What it cannot check: a view on a real screen (this process
// has no UIApplication), only the app on a phone shows that.
#include "mac_window.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" void gta6rt_ios_set_render_layer(void* ca_metal_layer);

static std::mutex g_mu;
static int g_checks = 0;
static std::vector<std::string> g_failures;
#define CHECK(c)                                                                                      \
    do {                                                                                              \
        const bool ok_ = static_cast<bool>(c);                                                        \
        std::lock_guard<std::mutex> l_(g_mu);                                                         \
        ++g_checks;                                                                                   \
        if (!ok_) g_failures.push_back("line " + std::to_string(__LINE__) + ": " #c);                 \
    } while (0)

using Clock = std::chrono::steady_clock;
static double ms_since(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

template <class F>
static bool wait_until(F f, int timeout_ms) {
    const auto t0 = Clock::now();
    while (!f()) {
        if (ms_since(t0) > timeout_ms) return false;
        usleep(5000);
    }
    return true;
}

static CAMetalLayer* layer_of(gta6rt_mac_window* w) { return (__bridge CAMetalLayer*)gta6rt_mac_window_metal_layer(w); }

static CAMetalLayer* g_app_layer = nil;  // the stand-in for the game screen's layer
static std::atomic<bool> g_busy_done{false};  // a global: a block copies what it captures, and an atomic cannot be copied

static void hidden_windows() {
    gta6rt_mac_window* w = gta6rt_mac_window_create("hidden", 640, 360, 0);
    CHECK(w != nullptr);
    if (!w) return;
    CHECK(gta6rt_mac_window_alive(w) != 0);
    CHECK(gta6rt_mac_window_visible(w) == 0);
    CAMetalLayer* l = layer_of(w);
    CHECK(l != nil);
    CHECK(l.device != nil);
    CHECK(l.drawableSize.width == 640 && l.drawableSize.height == 360);
    uint32_t x = 0, y = 0;
    CHECK(gta6rt_mac_window_client_pixels(w, &x, &y) == 1 && x == 640 && y == 360);
    CHECK(gta6rt_mac_window_close_requested(w) == 0);
    CHECK(gta6rt_mac_window_pump_events(0.0) == 0);
    gta6rt_mac_window_set_title(w, "a title");  // nothing to show it on, must not crash
    gta6rt_mac_window_destroy(w);
    CHECK(gta6rt_mac_window_alive(w) == 0);
    CHECK(gta6rt_mac_window_metal_layer(w) == nullptr);
    gta6rt_mac_window_destroy(w);  // twice is harmless

    CHECK(gta6rt_mac_window_create("zero width", 0, 360, 0) == nullptr);
    CHECK(gta6rt_mac_window_create("zero height", 640, 0, 1) == nullptr);
}

// A visible window with no layer from the app and no screen in this process: the main queue answers, there is nothing to put a view
// on, so the title gets a window with a bare layer (not visible) at once, not a null window and not a wait of the full 5 s.
static void visible_without_a_layer() {
    gta6rt_ios_set_render_layer(nullptr);
    const auto t0 = Clock::now();
    gta6rt_mac_window* v = gta6rt_mac_window_create("no screen", 1280, 720, 1);
    const double ms = ms_since(t0);
    CHECK(v != nullptr);
    CHECK(ms < 2000);
    if (!v) return;
    CHECK(gta6rt_mac_window_visible(v) == 0);
    CHECK(layer_of(v) != nil);
    CHECK(gta6rt_mac_window_find_largest(nullptr) == nullptr);  // a window that is not visible is not the title's
    gta6rt_mac_window_destroy(v);
}

// The layer the app hands over: the first visible window renders into it, one window at a time.
static void app_layer() {
    g_app_layer = [CAMetalLayer layer];
    gta6rt_ios_set_render_layer((__bridge void*)g_app_layer);

    const auto t0 = Clock::now();
    gta6rt_mac_window* w1 = gta6rt_mac_window_create("title", 1280, 720, 1);
    CHECK(w1 != nullptr);
    CHECK(ms_since(t0) < 1000);
    if (!w1) return;
    CHECK(gta6rt_mac_window_visible(w1) == 1);
    CHECK(layer_of(w1) == g_app_layer);
    CHECK(g_app_layer.device != nil);
    CHECK(g_app_layer.drawableSize.width == 1280 && g_app_layer.drawableSize.height == 720);
    CHECK(gta6rt_mac_window_find_largest(nullptr) == w1);
    CHECK(gta6rt_mac_window_find_largest(w1) == nullptr);
    // The picture keeps its proportions on the phone's screen: set on the main queue, so wait for it.
    CHECK(wait_until([] { return [g_app_layer.contentsGravity isEqualToString:kCAGravityResizeAspect]; }, 2000));

    // A second visible window cannot share the layer: it gets a layer of its own (not visible).
    gta6rt_mac_window* w2 = gta6rt_mac_window_create("second", 640, 360, 1);
    CHECK(w2 != nullptr);
    if (w2) {
        CHECK(layer_of(w2) != g_app_layer);
        CHECK(gta6rt_mac_window_visible(w2) == 0);
        CHECK(gta6rt_mac_window_find_largest(nullptr) == w1);
        gta6rt_mac_window_destroy(w2);
    }
    CHECK(layer_of(w1) == g_app_layer);  // destroying the other window left the first alone

    // Once the first is gone the layer serves the next visible window.
    gta6rt_mac_window_destroy(w1);
    CHECK(gta6rt_mac_window_alive(w1) == 0);
    gta6rt_mac_window* w3 = gta6rt_mac_window_create("again", 1920, 1080, 1);
    CHECK(w3 != nullptr);
    if (!w3) return;
    CHECK(layer_of(w3) == g_app_layer);
    CHECK(gta6rt_mac_window_visible(w3) == 1);

    // A resize of the title's window: the size reads back at once, the layer's drawable follows through the main queue.
    gta6rt_mac_window_set_client_size(w3, 800, 450);
    uint32_t x = 0, y = 0;
    CHECK(gta6rt_mac_window_client_pixels(w3, &x, &y) == 1 && x == 800 && y == 450);
    CHECK(wait_until([] { return g_app_layer.drawableSize.width == 800 && g_app_layer.drawableSize.height == 450; }, 2000));
    gta6rt_mac_window_set_client_size(w3, 0, 450);  // ignored
    CHECK(gta6rt_mac_window_client_pixels(w3, &x, &y) == 1 && x == 800 && y == 450);
    gta6rt_mac_window_destroy(w3);
}

// The main thread is busy (a long block on the main queue): the title's thread must not hang with it.
static void main_thread_busy() {
    g_busy_done = false;
    dispatch_async(dispatch_get_main_queue(), ^{
        usleep(1500 * 1000);
        g_busy_done = true;
    });
    usleep(100 * 1000);  // the main thread has picked the block up

    // With the app's layer there is no main-queue step at all.
    gta6rt_ios_set_render_layer((__bridge void*)g_app_layer);
    auto t0 = Clock::now();
    gta6rt_mac_window* w = gta6rt_mac_window_create("adopt while main is busy", 1280, 720, 1);
    CHECK(w != nullptr);
    CHECK(ms_since(t0) < 300);
    if (w) {
        CHECK(layer_of(w) == g_app_layer);
        gta6rt_mac_window_destroy(w);
    }

    // Without it the call asks the main queue and gives up after the wait it was given.
    gta6rt_ios_set_render_layer(nullptr);
    gta6rt_mac_window_set_main_wait_ms(200);
    t0 = Clock::now();
    gta6rt_mac_window* v = gta6rt_mac_window_create("wait for main", 1280, 720, 1);
    const double ms = ms_since(t0);
    CHECK(v != nullptr);
    CHECK(ms >= 150 && ms < 1000);
    if (v) {
        CHECK(gta6rt_mac_window_visible(v) == 0);
        CHECK(layer_of(v) != nil);
        gta6rt_mac_window_destroy(v);
    }
    gta6rt_mac_window_set_main_wait_ms(5000);
    // The block the call left on the main queue runs when the main thread is free again: it must find nothing to do and not crash.
    CHECK(wait_until([] { return g_busy_done.load(); }, 5000));
    usleep(100 * 1000);
}

// Several threads making, resizing and destroying windows at once.
static void many_threads() {
    std::atomic<int> bad{0};
    std::vector<std::thread> ts;
    for (int t = 0; t < 6; ++t) {
        ts.emplace_back([&bad, t] {
            @autoreleasepool {
                for (int i = 0; i < 150; ++i) {
                    const uint32_t w = 64 + uint32_t(t), h = 48 + uint32_t(i % 7);
                    gta6rt_mac_window* win = gta6rt_mac_window_create("thread", w, h, 0);
                    if (!win || !gta6rt_mac_window_alive(win)) { ++bad; continue; }
                    gta6rt_mac_window_set_client_size(win, w + 1, h + 1);
                    uint32_t x = 0, y = 0;
                    if (!gta6rt_mac_window_client_pixels(win, &x, &y) || x != w + 1 || y != h + 1) ++bad;
                    gta6rt_mac_window_destroy(win);  // (alive() of a destroyed handle is not checked here: another thread may already hold the address)
                }
            }
        });
    }
    for (auto& t : ts) t.join();
    CHECK(bad.load() == 0);
}

int main() {
    @autoreleasepool {
        if (!MTLCreateSystemDefaultDevice()) {
            std::printf("FAIL no Metal device in this process: the window code cannot be exercised here\n");
            return 2;
        }
        // On the main thread a visible window is made directly: it must not wait for the main queue it is running on.
        {
            gta6rt_ios_set_render_layer(nullptr);
            const auto t0 = Clock::now();
            gta6rt_mac_window* w = gta6rt_mac_window_create("on main", 320, 200, 1);
            CHECK(w != nullptr);
            CHECK(ms_since(t0) < 2000);
            if (w) {
                CHECK(gta6rt_mac_window_visible(w) == 0);  // no screen in this process
                gta6rt_mac_window_destroy(w);
            }
        }

        std::atomic<bool> done{false};
        std::thread title([&done] {
            @autoreleasepool {
                hidden_windows();
                visible_without_a_layer();
                app_layer();
                main_thread_busy();
                many_threads();
            }
            done = true;
        });
        while (!done.load()) CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);
        title.join();

        std::printf("%d checks, %zu failed\n", g_checks, g_failures.size());
        for (const std::string& f : g_failures) std::printf("FAIL %s\n", f.c_str());
        return g_failures.empty() ? 0 : 1;
    }
}
