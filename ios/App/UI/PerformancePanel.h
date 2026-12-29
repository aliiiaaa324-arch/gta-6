#pragma once

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

// The numbers over the game (option "hud": nothing, the frame rate, everything), on the side of option "hud_side". Every one is measured on
// this phone; what is not known is a dash. Touches go through it to the game.
@interface VIaPerformancePanel : UIView
@property(nonatomic, weak) CAMetalLayer* surface;  // the game's picture
@property(nonatomic) BOOL amongButtons;            // the on-screen buttons are there: everything goes between them
@property(nonatomic) BOOL shown;                   // whether its screen is in front: it measures only then
@end

NS_ASSUME_NONNULL_END
