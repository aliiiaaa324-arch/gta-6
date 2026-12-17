// Presentation windows on iOS: the iOS implementation of mac_window.h.
//
// The app's game screen owns a CAMetalLayer (ios/MetalSurface.mm, the view of VIaGameViewController). The app hands it over with
// gta6rt_ios_set_render_layer() before the engine starts, and the first visible window the title creates renders into it: that
// layer is on the screen the user is looking at. Without one (a build that has no game screen), a visible window is a UIView of its
// own, made on the main thread in the view of the top-most presented screen. The title creates its windows on its own thread, so a
// visible window made that way is built through the main queue, as mac_window.h says; after the wait below without an answer the
// call falls back to a bare layer and says so. A hidden window is only a CAMetalLayer, which any thread may create.
#include "mac_window.h"

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <UIKit/UIKit.h>

#include <atomic>
#include <cstdio>
#include <memory>
#include <mutex>
#include <unordered_map>

struct gta6rt_mac_window {
    CAMetalLayer* layer = nil;
    UIView* view = nil;  // only for a window that made its own view
    uint32_t w = 0, h = 0;
    bool visible = false;
    bool app_layer = false;  // renders into the layer the app handed over
};

@interface MandyRenderView : UIView
@end
@implementation MandyRenderView
+ (Class)layerClass { return CAMetalLayer.class; }
@end

namespace {

std::mutex mu;
std::unordered_map<const gta6rt_mac_window*, std::shared_ptr<gta6rt_mac_window>> windows;
CAMetalLayer* g_app_layer = nil;  // strong: the game screen's layer
bool g_app_layer_in_use = false;
std::atomic<uint32_t> g_main_wait_ms{5000};

std::shared_ptr<gta6rt_mac_window> lookup(const gta6rt_mac_window* w) {
    std::lock_guard<std::mutex> l(mu);
    auto i = windows.find(w);
    return i == windows.end() ? std::shared_ptr<gta6rt_mac_window>{} : i->second;
}

// Main thread only. The view of the screen the user is looking at: the key window's root view controller, then whatever it presents
// full screen (the app's game screen is presented, so the root's own view is behind it). An alert is not a screen to draw under.
UIView* top_presented_view() {
    UIWindow* key = nil;
    UIWindow* any = nil;
    for (UIScene* s in UIApplication.sharedApplication.connectedScenes)
        if ([s isKindOfClass:UIWindowScene.class])
            for (UIWindow* win in ((UIWindowScene*)s).windows) {
                if (win.isKeyWindow) key = win;
                if (!any) any = win;
            }
    UIViewController* top = (key ?: any).rootViewController;
    UIViewController* next = nil;
    while ((next = top.presentedViewController) && ![next isKindOfClass:UIAlertController.class]) top = next;
    return top.view;
}

struct RenderView {
    UIView* view = nil;
    CAMetalLayer* layer = nil;
};

struct ViewRequest {
    std::mutex m;
    bool abandoned = false;
    RenderView out;
};

// A view of its own, built on the main thread (directly when this is the main thread: waiting for itself would never end). Empty when
// there is no screen to put it on or the main queue does not answer within wait_ms.
RenderView make_render_view(uint32_t wait_ms) {
    auto req = std::make_shared<ViewRequest>();
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    void (^make)(void) = ^{
        UIView* parent = top_presented_view();
        std::lock_guard<std::mutex> l(req->m);
        if (parent && !req->abandoned) {
            MandyRenderView* v = [[MandyRenderView alloc] initWithFrame:parent.bounds];
            v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
            v.userInteractionEnabled = NO;  // the screen's own controls keep the touches
            [parent insertSubview:v atIndex:0];  // behind them
            req->out.view = v;
            req->out.layer = (CAMetalLayer*)v.layer;
        }
        dispatch_semaphore_signal(done);
    };
    if ([NSThread isMainThread]) {
        make();
    } else {
        dispatch_async(dispatch_get_main_queue(), make);
        if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, int64_t(wait_ms) * NSEC_PER_MSEC)) != 0) {
            std::lock_guard<std::mutex> l(req->m);
            // The block may have finished just as the wait ran out: then the view exists and is ours. Otherwise it must find the
            // request abandoned and leave the screen alone.
            if (!req->out.view) {
                req->abandoned = true;
                return {};
            }
        }
    }
    std::lock_guard<std::mutex> l(req->m);
    return req->out;
}

}  // namespace

// The layer the first visible window renders into: the CAMetalLayer of the app's game screen. Kept (strongly) until replaced.
extern "C" void gta6rt_ios_set_render_layer(void* ca_metal_layer) {
    std::lock_guard<std::mutex> l(mu);
    g_app_layer = (__bridge CAMetalLayer*)ca_metal_layer;
    g_app_layer_in_use = false;
}

gta6rt_mac_window* gta6rt_mac_window_create(const char*, uint32_t w, uint32_t h, int visible) {
    if (!w || !h) return nullptr;
    auto p = std::make_shared<gta6rt_mac_window>();
    p->w = w;
    p->h = h;
    if (visible) {
        CAMetalLayer* app = nil;
        {
            std::lock_guard<std::mutex> l(mu);
            if (g_app_layer && !g_app_layer_in_use) {
                app = g_app_layer;
                g_app_layer_in_use = true;
            }
        }
        if (app) {
            p->layer = app;
            p->app_layer = true;
            p->visible = true;
            // The title's picture keeps its proportions on the phone's screen (black bars where they differ), not stretched to it.
            dispatch_async(dispatch_get_main_queue(), ^{ app.contentsGravity = kCAGravityResizeAspect; });
        } else if (RenderView rv = make_render_view(g_main_wait_ms.load()); rv.view) {
            p->view = rv.view;
            p->layer = rv.layer;
            p->visible = true;
        } else {
            std::fprintf(stderr, "[rt] window: no screen answered for a visible window; using a bare layer\n");
            p->layer = [CAMetalLayer layer];
        }
    } else {
        p->layer = [CAMetalLayer layer];
    }
    p->layer.device = MTLCreateSystemDefaultDevice();
    p->layer.drawableSize = CGSizeMake(w, h);
    if (!p->layer.device) {
        if (p->app_layer) {
            std::lock_guard<std::mutex> l(mu);
            g_app_layer_in_use = false;
        }
        if (p->view) {
            UIView* v = p->view;
            dispatch_async(dispatch_get_main_queue(), ^{ [v removeFromSuperview]; });
        }
        return nullptr;
    }
    std::lock_guard<std::mutex> l(mu);
    windows.emplace(p.get(), p);
    return p.get();
}

void gta6rt_mac_window_destroy(gta6rt_mac_window* w) {
    auto p = lookup(w);
    if (!p) return;
    {
        std::lock_guard<std::mutex> l(mu);
        windows.erase(w);
        if (p->app_layer) g_app_layer_in_use = false;  // the game screen's layer can serve the next visible window
    }
    if (p->view) {
        UIView* v = p->view;
        dispatch_async(dispatch_get_main_queue(), ^{ [v removeFromSuperview]; });
    }
}

int gta6rt_mac_window_alive(const gta6rt_mac_window* w) { return !!lookup(w); }

void* gta6rt_mac_window_metal_layer(gta6rt_mac_window* w) {
    auto p = lookup(w);
    return p ? (__bridge void*)p->layer : nullptr;
}

int gta6rt_mac_window_client_pixels(const gta6rt_mac_window* w, uint32_t* x, uint32_t* y) {
    std::lock_guard<std::mutex> l(mu);
    auto i = windows.find(w);
    if (i == windows.end()) return 0;
    if (x) *x = i->second->w;
    if (y) *y = i->second->h;
    return 1;
}

int gta6rt_mac_window_visible(const gta6rt_mac_window* w) {
    auto p = lookup(w);
    return p && p->visible;
}

void gta6rt_mac_window_set_title(gta6rt_mac_window*, const char*) {}

void gta6rt_mac_window_set_client_size(gta6rt_mac_window* w, uint32_t x, uint32_t y) {
    auto p = lookup(w);
    if (!p || !x || !y) return;
    {
        std::lock_guard<std::mutex> l(mu);
        p->w = x;
        p->h = y;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ p->layer.drawableSize = CGSizeMake(x, y); });
}

int gta6rt_mac_window_close_requested(const gta6rt_mac_window* w) { return !lookup(w); }

gta6rt_mac_window* gta6rt_mac_window_find_largest(const gta6rt_mac_window* exclude) {
    std::lock_guard<std::mutex> l(mu);
    gta6rt_mac_window* best = nullptr;
    uint64_t area = 0;
    for (auto& e : windows) {
        auto p = e.second;
        if (p.get() != exclude && p->visible && uint64_t(p->w) * p->h > area) {
            best = p.get();
            area = uint64_t(p->w) * p->h;
        }
    }
    return best;
}

int gta6rt_mac_window_pump_events(double) { return 0; }

void gta6rt_mac_window_set_main_wait_ms(uint32_t ms) { g_main_wait_ms.store(ms ? ms : 5000); }
