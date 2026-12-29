#pragma once

// The first page: STORY MODE with what is left to do before it, the one button that takes the person into their game, FPS Boost, how the last
// run ended, and along the lower side the way to what people change most.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaPlayViewController : VIaPageViewController
@property(nonatomic, readonly) UIButton* play;  // as it is now: the page makes a new one when something changes
@end

NS_ASSUME_NONNULL_END
