#pragma once

// The first page: the one button that takes the person into their game, with what is still missing on the way, the settings people change
// most, how the last run ended, and the game itself.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaPlayViewController : VIaPageViewController
@property(nonatomic, readonly) UIButton* play;  // as it is now: the page makes a new one when something changes
- (void)changeQuickOptions;
@end

NS_ASSUME_NONNULL_END
