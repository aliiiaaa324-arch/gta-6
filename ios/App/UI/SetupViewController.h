#pragma once

// What stands between this phone and the game (Setup.h), one line for each thing with a button that puts it right, and the way to the pages
// that say more: everything measured on this phone, and what the parts of the engine do.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaSetupViewController : VIaPageViewController
- (void)openDetails;
- (void)openLayers;
@end

NS_ASSUME_NONNULL_END
