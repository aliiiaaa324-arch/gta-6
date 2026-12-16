#import "MetalSurface.h"
#import <Metal/Metal.h>
#include "gta6rt_metal/metal_backend.h"
#include <atomic>
namespace gta6rt::metal {
namespace {
class IOSWindow final : public Window {
    VIaMetalSurface* view_;
    CAMetalLayer* layer_;
    uint32_t w_, h_;
    bool visible_;
public:
    IOSWindow(VIaMetalSurface* v, CAMetalLayer* l, uint32_t w, uint32_t h, bool visible): view_(v), layer_(l), w_(w), h_(h), visible_(visible) {}
    ~IOSWindow() override { if (view_) { VIaMetalSurface* v = view_; if ([NSThread isMainThread]) [v removeFromSuperview]; else dispatch_async(dispatch_get_main_queue(), ^{ [v removeFromSuperview]; }); } }
    void* layer() override { return (__bridge void*)layer_; }
    bool visible() const override { return visible_; }
    uint32_t width() const override { return w_; }
    uint32_t height() const override { return h_; }
    int pump_events(double) override { return 0; } // UIApplication owns the event loop.
};
}
std::unique_ptr<Window> create_window(const char*, uint32_t w, uint32_t h, bool visible) {
    if (!w || !h) return nullptr;
    if (!visible) { CAMetalLayer* l = [CAMetalLayer layer]; l.device = MTLCreateSystemDefaultDevice(); l.drawableSize = CGSizeMake(w,h); return std::make_unique<IOSWindow>(nil,l,w,h,false); }
    // Avoid synchronous main-thread dispatch deadlocks: caller must create visible windows on main.
    if (![NSThread isMainThread]) return nullptr;
    UIWindow* window = nil;
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:UIWindowScene.class] || scene.activationState != UISceneActivationStateForegroundActive) continue;
        for (UIWindow* candidate in ((UIWindowScene*)scene).windows) if (candidate.isKeyWindow) { window = candidate; break; }
        if (window) break;
    }
    UIView* parent = window.rootViewController.view;
    if (!parent) return nullptr;
    VIaMetalSurface* v = [[VIaMetalSurface alloc] initWithFrame:parent.bounds];
    v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [parent addSubview:v]; [v layoutIfNeeded];
    return std::make_unique<IOSWindow>(v,v.metalLayer,w,h,true);
}
}
