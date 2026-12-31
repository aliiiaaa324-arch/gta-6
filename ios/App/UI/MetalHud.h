#pragma once

// Apple's own Metal performance HUD over the game (the "metal_hud" option). iOS shows it in apps signed for development only, and it has to be
// asked for before Metal is loaded: prepare() runs first in main(). Switched on later, it can need another opening of the app.

#import <QuartzCore/CAMetalLayer.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaMetalHud : NSObject
+ (void)prepare;
+ (void)followOn:(CAMetalLayer*)layer;  // shows or hides it there now, and with every change of the option
@end

NS_ASSUME_NONNULL_END
