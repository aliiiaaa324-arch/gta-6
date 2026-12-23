#pragma once

// The full-screen game surface: the Metal layer the engine renders into, the on-screen gamepad on top, the button of the menu over the
// game (GameMenu.h) and an optional stats overlay. Landscape only.

#import <UIKit/UIKit.h>

#import "MetalSurface.h"
#import "TouchControlsView.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaGameViewController : UIViewController
@property(nonatomic, readonly) VIaMetalSurface* surface;
@property(nonatomic, readonly) VIaTouchControlsView* pad;
- (void)engineStarting;
- (void)openMenu;
@end

NS_ASSUME_NONNULL_END
