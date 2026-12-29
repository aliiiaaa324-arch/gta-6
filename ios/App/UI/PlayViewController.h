#pragma once

// The first page: STORY MODE with what is to be done before it or how the last run ended, the state of the three things the game needs, FPS
// Boost, and the one large button that takes the person into their game.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaPlayViewController : VIaPageViewController
@property(nonatomic, readonly) UIButton* play;  // as it is now: the page makes a new one when something changes
@end

NS_ASSUME_NONNULL_END
