#pragma once

// A controller drawn from a VIaPadSample: sticks, face buttons, d-pad, bumpers, analog triggers, the menu buttons and,
// on a PlayStation pad, the touchpad with the finger positions. PlayStation shapes on a DualSense / DualShock 4, letters
// on anything else. Dimmed while no controller is connected.

#import <UIKit/UIKit.h>

#import "PadHub.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaPadTestView : UIView
@property(nonatomic) NSInteger family;   // via::app::PadFamily
@property(nonatomic) BOOL connected;
- (void)setSample:(VIaPadSample)sample;
@end

NS_ASSUME_NONNULL_END
