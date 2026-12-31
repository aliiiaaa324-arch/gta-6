#import "MetalHud.h"

#import "LogBuffer.h"
#import "Settings.h"

#include <cstdlib>

@implementation VIaMetalHud

static BOOL gPrepared;

static BOOL Wanted() { return [VIaSettings.shared valueOf:"metal_hud"] == "on"; }

// Apple names the key in two ways: "Monitoring your Metal app's graphics performance" and Tech Talk 110339.
static void Remember(BOOL on) {
    for (NSString* key in @[ @"MetalHUDForceEnabled", @"MetalForceHudEnabled" ]) {
        if (on) [NSUserDefaults.standardUserDefaults setBool:YES forKey:key];
        else [NSUserDefaults.standardUserDefaults removeObjectForKey:key];
    }
}

+ (void)prepare {
    gPrepared = Wanted();
    Remember(gPrepared);
    if (!gPrepared) return;
    setenv("MTL_HUD_ENABLED", "1", 1);
    setenv("MTL_HUD_ALIGNMENT", "topcenter", 0);  // the corners hold the app's panel and its buttons
}

+ (void)followOn:(CAMetalLayer*)layer {
    [self showOn:layer];
    __weak CAMetalLayer* weak = layer;
    __block id token = [NSNotificationCenter.defaultCenter addObserverForName:VIaSettingsDidChange object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) {
        if (weak) return [VIaMetalHud showOn:weak];
        if (token) [NSNotificationCenter.defaultCenter removeObserver:token];
        token = nil;
    }];
}

+ (void)showOn:(CAMetalLayer*)layer {
    const BOOL on = Wanted();
    Remember(on);
    NSDictionary* now = on ? @{@"mode" : @"default"} : gPrepared ? @{@"mode" : @"disabled"} : nil;
    if (layer.developerHUDProperties == now || [layer.developerHUDProperties isEqual:now]) return;
    layer.developerHUDProperties = now;
    if (on && !gPrepared) [VIaLog add:@"Metal HUD: asked for after the start; if it does not show, close the app and open it again"];
}

@end
