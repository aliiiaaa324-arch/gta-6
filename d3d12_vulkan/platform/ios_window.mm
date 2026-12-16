#include "mac_window.h"
#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
#import <Metal/Metal.h>
#include <mutex>
#include <unordered_map>
#include <memory>
struct gta6rt_mac_window { CAMetalLayer* layer; UIView* view; uint32_t w,h; bool visible; };
@interface MandyRenderView : UIView
@end
@implementation MandyRenderView
+ (Class)layerClass { return CAMetalLayer.class; }
@end
static std::mutex mu;
static std::unordered_map<const gta6rt_mac_window*,std::shared_ptr<gta6rt_mac_window>> windows;
static auto lookup(const gta6rt_mac_window* w) { std::lock_guard<std::mutex> l(mu); auto i=windows.find(w); return i==windows.end()?std::shared_ptr<gta6rt_mac_window>{}:i->second; }
gta6rt_mac_window* gta6rt_mac_window_create(const char*,uint32_t w,uint32_t h,int visible) {
 if(!w||!h) return nullptr;
 auto p=std::make_shared<gta6rt_mac_window>(); p->w=w;p->h=h;p->visible=false;
 if(visible) { if(!NSThread.isMainThread) return nullptr; UIWindow* key=nil; for(UIScene* s in UIApplication.sharedApplication.connectedScenes) if([s isKindOfClass:UIWindowScene.class]) for(UIWindow* win in ((UIWindowScene*)s).windows) if(win.isKeyWindow) key=win; UIView* parent=key.rootViewController.view; if(!parent) return nullptr; p->view=[[MandyRenderView alloc] initWithFrame:parent.bounds]; p->view.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight; [parent addSubview:p->view]; p->layer=(CAMetalLayer*)p->view.layer; p->visible=true; }
 else p->layer=[CAMetalLayer layer];
 p->layer.device=MTLCreateSystemDefaultDevice(); p->layer.drawableSize=CGSizeMake(w,h); if(!p->layer.device){[p->view removeFromSuperview];return nullptr;} std::lock_guard<std::mutex> l(mu); windows.emplace(p.get(),p); return p.get();
}
void gta6rt_mac_window_destroy(gta6rt_mac_window* w){auto p=lookup(w);if(!p)return; {std::lock_guard<std::mutex> l(mu);windows.erase(w);} if(p->view) dispatch_async(dispatch_get_main_queue(),^{[p->view removeFromSuperview];});}
int gta6rt_mac_window_alive(const gta6rt_mac_window* w){return !!lookup(w);}
void* gta6rt_mac_window_metal_layer(gta6rt_mac_window* w){auto p=lookup(w);return p?(__bridge void*)p->layer:nullptr;}
int gta6rt_mac_window_client_pixels(const gta6rt_mac_window* w,uint32_t* x,uint32_t* y){std::lock_guard<std::mutex> l(mu);auto i=windows.find(w);if(i==windows.end())return 0;if(x)*x=i->second->w;if(y)*y=i->second->h;return 1;}
int gta6rt_mac_window_visible(const gta6rt_mac_window* w){auto p=lookup(w);return p&&p->visible;}
void gta6rt_mac_window_set_title(gta6rt_mac_window*,const char*){}
void gta6rt_mac_window_set_client_size(gta6rt_mac_window* w,uint32_t x,uint32_t y){auto p=lookup(w);if(!p||!x||!y)return;{std::lock_guard<std::mutex> l(mu);p->w=x;p->h=y;}dispatch_async(dispatch_get_main_queue(),^{p->layer.drawableSize=CGSizeMake(x,y);});}
int gta6rt_mac_window_close_requested(const gta6rt_mac_window* w){return !lookup(w);}
gta6rt_mac_window* gta6rt_mac_window_find_largest(const gta6rt_mac_window* exclude){std::lock_guard<std::mutex> l(mu);gta6rt_mac_window* best=nullptr;uint64_t area=0;for(auto& e:windows){auto p=e.second;if(p.get()!=exclude&&p->visible&&uint64_t(p->w)*p->h>area){best=p.get();area=uint64_t(p->w)*p->h;}}return best;}
int gta6rt_mac_window_pump_events(double){return 0;}
void gta6rt_mac_window_set_main_wait_ms(uint32_t){}
