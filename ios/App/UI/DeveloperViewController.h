#pragma once

// The internal tests (DevTestCases.h) with a button to run them, what each one found, and a report to copy. The Code page opens it, only
// while developer options are on (DeveloperMode.h); a player never sees it.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaDeveloperViewController : VIaPageViewController
// Starts the whole suite as if "Run all tests" had been tapped, and calls `done` (main queue) when it has finished. The Simulator
// screenshot run uses this.
- (void)runAllTestsThen:(nullable void (^)(void))done;
@end

NS_ASSUME_NONNULL_END
