#pragma once

// The page SUPPORT: what stands between this phone and the game (Setup.h), one line for each thing with a button that puts it right; how to
// get JIT on the phone alone; this phone; and what to do when something goes wrong.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaSetupViewController : VIaPageViewController
- (void)openDetails;
- (void)openLayers;
@end

NS_ASSUME_NONNULL_END
