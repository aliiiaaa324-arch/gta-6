#pragma once

// The Developer tab: the internal tests (DevTestCases.h) with a button to run them, what each one found, and a report to copy.
// It is opened from the Device tab, which offers it only while developer options are on (DeveloperMode.h); a player never sees it.

#import "DevTestCases.h"
#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaDeveloperViewController : VIaPageViewController
// `gameFacts` is asked, on the main queue, by the checks that look at the game in the Library (see VIaGameFactsBlock).
- (instancetype)initWithGameFacts:(VIaGameFactsBlock)gameFacts;
// Starts the whole suite as if "Run all tests" had been tapped, and calls `done` (main queue) when it has finished. The Simulator
// screenshot run uses this.
- (void)runAllTestsThen:(nullable void (^)(void))done;
@end

NS_ASSUME_NONNULL_END
