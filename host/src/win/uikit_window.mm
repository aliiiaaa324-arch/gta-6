// UIKit side of the host's windows: the iOS implementation of appkit_window.h.
//
// On iOS there is one full-screen scene and no window chrome, so most of what appkit_window.mm does (aspect lock, menu,
// full-screen toggle, cursor capture, minimise) has nothing to act on. What the Win32 shim in window_shim.cpp still
// needs, and what this file reports from UIKit:
//   - the screen geometry (host_win_screen_info / host_win_plan_size), in pixels, landscape;
//   - focus and application activation (UIApplication did-become-active / will-resign-active), reported as
//     HOST_WIN_EV_FOCUS + HOST_WIN_EV_APP_ACTIVE;
//   - minimise / restore, which iOS spells as entering the background / returning to the foreground;
//   - size and DPI changes of the render view (rotation, split-screen), reported through KVO on the layer's bounds.
// A window counts as always full screen. Every UIKit call runs on the main thread; calls from other threads are
// queued to it and the ones that need an answer wait up to 5 s, as in the AppKit version.
#include "appkit_window.h"

#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>

#include "gta6rt_hud/hud.h"
#include "win_core.h"

namespace {

struct Entry;
std::mutex g_mu;
std::vector<std::shared_ptr<Entry>> g_entries;

struct Entry {
    gta6rt_mac_window* window = nullptr;
    __weak UIView* view = nil;
    host_win_event_fn fn = nullptr;
    void* ctx = nullptr;
    NSMutableArray* tokens = nil;  // NSNotificationCenter observer tokens
    id bounds_observer = nil;      // KVO observer of the layer's bounds
    uint32_t logical_w = 0, logical_h = 0;
    std::atomic<int32_t> x{0}, y{0};
    std::atomic<uint32_t> w{0}, h{0};
    std::atomic<bool> minimized{false};
};

void run_on_main(void (^block)(void)) {
    if ([NSThread isMainThread]) block();
    else dispatch_async(dispatch_get_main_queue(), block);
}

bool run_on_main_wait(void (^block)(void), int ms = 5000) {
    if ([NSThread isMainThread]) {
        block();
        return true;
    }
    auto done = std::make_shared<dispatch_semaphore_t>(dispatch_semaphore_create(0));
    dispatch_async(dispatch_get_main_queue(), ^{
        block();
        dispatch_semaphore_signal(*done);
    });
    return dispatch_semaphore_wait(*done, dispatch_time(DISPATCH_TIME_NOW, int64_t(ms) * NSEC_PER_MSEC)) == 0;
}

std::shared_ptr<Entry> find_entry(const gta6rt_mac_window* window) {
    std::lock_guard lock(g_mu);
    for (auto& e : g_entries)
        if (e->window == window) return e;
    return nullptr;
}

UIScreen* main_screen() {
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes)
        if ([scene isKindOfClass:UIWindowScene.class]) return ((UIWindowScene*)scene).screen;
    return UIScreen.mainScreen;
}

host_win_screen read_screen() {
    host_win_screen s{};
    UIScreen* screen = main_screen();
    if (!screen) return s;
    s.scale = screen.nativeScale > 0 ? screen.nativeScale : screen.scale;
    // nativeBounds is always portrait-up in pixels; the game runs in landscape.
    const CGRect nb = screen.nativeBounds;
    const double longer = std::fmax(nb.size.width, nb.size.height);
    const double shorter = std::fmin(nb.size.width, nb.size.height);
    s.width_px = static_cast<uint32_t>(longer);
    s.height_px = static_cast<uint32_t>(shorter);
    s.area_w_px = longer;
    s.area_h_px = shorter;
    s.chrome_h_px = 0;
    return s;
}

void emit(const std::shared_ptr<Entry>& e, host_win_event_kind kind, int32_t a = 0, int32_t b = 0, int32_t c = 0,
          int32_t d = 0, int32_t f = 0, int32_t g = 0) {
    if (!e->fn) return;
    host_win_event ev{};
    ev.kind = kind;
    ev.v[0] = a;
    ev.v[1] = b;
    ev.v[2] = c;
    ev.v[3] = d;
    ev.v[4] = f;
    ev.v[5] = g;
    e->fn(e->ctx, e->window, &ev);
}

// Reads the view's pixel size (points x the screen scale) into the entry.
void refresh_geometry(const std::shared_ptr<Entry>& e) {
    UIView* view = e->view;
    if (!view) return;
    const CGFloat scale = view.window.screen ? view.window.screen.nativeScale : UIScreen.mainScreen.nativeScale;
    const CGRect b = view.bounds;
    e->x = 0;
    e->y = 0;
    e->w = static_cast<uint32_t>(std::lround(b.size.width * scale));
    e->h = static_cast<uint32_t>(std::lround(b.size.height * scale));
}

void emit_size(const std::shared_ptr<Entry>& e) {
    refresh_geometry(e);
    emit(e, HOST_WIN_EV_SIZE, e->minimized.load() ? 1 : 2, static_cast<int32_t>(e->w.load()),
         static_cast<int32_t>(e->h.load()));
}

}  // namespace

// KVO target for the render view's layer bounds.
@interface HostWinBoundsObserver : NSObject
- (instancetype)initWithBlock:(void (^)(void))block;
@end
@implementation HostWinBoundsObserver {
    void (^_block)(void);
}
- (instancetype)initWithBlock:(void (^)(void))block {
    if ((self = [super init])) _block = [block copy];
    return self;
}
- (void)observeValueForKeyPath:(NSString*)keyPath
                      ofObject:(id)object
                        change:(NSDictionary*)change
                       context:(void*)context {
    if (_block) _block();
}
@end

extern "C" {

int host_win_screen_info(host_win_screen* out) {
    if (!out) return 0;
    auto result = std::make_shared<host_win_screen>();
    const bool ok = run_on_main_wait(^{ *result = read_screen(); });
    *out = *result;
    return ok && out->scale > 0;
}

int host_win_plan_size(uint32_t want_w, uint32_t want_h, uint32_t* out_w, uint32_t* out_h) {
    host_win_screen s{};
    if (!host_win_screen_info(&s)) {
        *out_w = want_w;
        *out_h = want_h;
        return 0;
    }
    const host::win::Size fit = host::win::fit_client(want_w, want_h, s.area_w_px, s.area_h_px, s.chrome_h_px);
    *out_w = fit.w;
    *out_h = fit.h;
    return 1;
}

int host_win_attach(gta6rt_mac_window* window, uint32_t logical_w, uint32_t logical_h, host_win_event_fn fn, void* ctx) {
    auto result = std::make_shared<int>(0);
    const bool answered = run_on_main_wait(^{
        // The view that owns the window's CAMetalLayer (ios_window.mm makes it a UIView whose layer is the layer).
        CAMetalLayer* layer = (__bridge CAMetalLayer*)gta6rt_mac_window_metal_layer(window);
        id delegate = layer ? layer.delegate : nil;
        UIView* view = [delegate isKindOfClass:UIView.class] ? (UIView*)delegate : nil;
        if (!view) return;  // an off-screen window has no UIView
        auto e = std::make_shared<Entry>();
        e->window = window;
        e->view = view;
        e->fn = fn;
        e->ctx = ctx;
        e->tokens = [NSMutableArray new];
        e->logical_w = logical_w;
        e->logical_h = logical_h;
        {
            std::lock_guard lock(g_mu);
            g_entries.push_back(e);
        }
        refresh_geometry(e);

        NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
        auto observe = [&](NSNotificationName name, void (^handler)(const std::shared_ptr<Entry>&)) {
            std::weak_ptr<Entry> weak = e;
            id token = [nc addObserverForName:name
                                       object:nil
                                        queue:NSOperationQueue.mainQueue
                                   usingBlock:^(NSNotification*) {
                                       if (auto strong = weak.lock()) handler(strong);
                                   }];
            [e->tokens addObject:token];
        };
        observe(UIApplicationDidBecomeActiveNotification, ^(const std::shared_ptr<Entry>& x) {
            emit(x, HOST_WIN_EV_APP_ACTIVE, 1);
            emit(x, HOST_WIN_EV_FOCUS, 1);
        });
        observe(UIApplicationWillResignActiveNotification, ^(const std::shared_ptr<Entry>& x) {
            emit(x, HOST_WIN_EV_FOCUS, 0);
            emit(x, HOST_WIN_EV_APP_ACTIVE, 0);
        });
        observe(UIApplicationDidEnterBackgroundNotification, ^(const std::shared_ptr<Entry>& x) {
            x->minimized = true;  // iOS' minimise
            emit_size(x);
        });
        observe(UIApplicationWillEnterForegroundNotification, ^(const std::shared_ptr<Entry>& x) {
            x->minimized = false;
            emit_size(x);
        });
        observe(UIScreenModeDidChangeNotification, ^(const std::shared_ptr<Entry>& x) {
            const host_win_screen s = read_screen();
            emit(x, HOST_WIN_EV_DISPLAY, static_cast<int32_t>(s.width_px), static_cast<int32_t>(s.height_px), 32);
        });
        std::weak_ptr<Entry> weak = e;
        __weak UIView* weak_view = view;  // the observer lives in the registry: it must not keep the view alive
        e->bounds_observer = [[HostWinBoundsObserver alloc] initWithBlock:^{
            if (auto strong = weak.lock()) {
                emit_size(strong);
                UIView* v = weak_view;
                const int32_t dpi = static_cast<int32_t>(96.0 * (v.window.screen ? v.window.screen.nativeScale : 1.0));
                emit(strong, HOST_WIN_EV_DPI, dpi, 0, 0, static_cast<int32_t>(strong->w.load()),
                     static_cast<int32_t>(strong->h.load()));
            }
        }];
        [view.layer addObserver:e->bounds_observer forKeyPath:@"bounds" options:0 context:nullptr];

        // The state the AppKit version reports at attach: the window is key and the app active.
        const bool active = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
        if (active) {
            emit(e, HOST_WIN_EV_APP_ACTIVE, 1);
            emit(e, HOST_WIN_EV_FOCUS, 1);
        }
        emit_size(e);
        gta6rt_hud_attach((__bridge void*)view);  // the overlay is a UILabel in the render view
        *result = 1;
    });
    if (!answered) std::fprintf(stderr, "[rt] host_win: the main queue did not answer attaching window %p\n", (void*)window);
    return *result;
}

void host_win_detach(gta6rt_mac_window* window) {
    auto e = find_entry(window);
    if (!e) return;
    {
        std::lock_guard lock(g_mu);
        for (auto it = g_entries.begin(); it != g_entries.end(); ++it)
            if (*it == e) {
                g_entries.erase(it);
                break;
            }
    }
    e->fn = nullptr;
    run_on_main(^{
        for (id token in e->tokens) [NSNotificationCenter.defaultCenter removeObserver:token];
        [e->tokens removeAllObjects];
        UIView* view = e->view;
        if (view) gta6rt_hud_detach((__bridge void*)view);
        if (view && e->bounds_observer) [view.layer removeObserver:e->bounds_observer forKeyPath:@"bounds"];
        e->bounds_observer = nil;
    });
}

// Hiding is all a ShowWindow command can do here: an iOS app cannot minimise, zoom or restore itself.
int host_win_show(gta6rt_mac_window* window, int cmd) {
    auto e = find_entry(window);
    if (!e) return 0;
    if (cmd < 0 || cmd > 10) return 0;
    run_on_main(^{
        UIView* view = e->view;
        if (view) view.hidden = (cmd == 0) ? YES : NO;
    });
    return 1;
}

int host_win_set_fullscreen(gta6rt_mac_window* window, int) { return find_entry(window) ? 1 : 0; }

int host_win_is_fullscreen(const gta6rt_mac_window* window) { return find_entry(window) ? 1 : 0; }

int host_win_client_rect(const gta6rt_mac_window* window, int32_t* x, int32_t* y, uint32_t* w, uint32_t* h) {
    auto e = find_entry(window);
    if (!e) return 0;
    if (x) *x = e->x.load();
    if (y) *y = e->y.load();
    if (w) *w = e->w.load();
    if (h) *h = e->h.load();
    return 1;
}

}  // extern "C"
