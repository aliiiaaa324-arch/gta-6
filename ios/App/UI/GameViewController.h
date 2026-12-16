#pragma once

// The full-screen game surface: the Metal layer the engine renders into, the on-screen gamepad on top, a pause button
// and an optional stats overlay. Landscape only.

#import <UIKit/UIKit.h>

#import "MetalSurface.h"
#import "TouchControlsView.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaGameViewController : UIViewController
@property(nonatomic, readonly) VIaMetalSurface* surface;
@property(nonatomic, readonly) VIaTouchControlsView* pad;
- (void)engineStarting;
@end

NS_ASSUME_NONNULL_END
