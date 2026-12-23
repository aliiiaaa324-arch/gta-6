#pragma once

// The programming page of the developer build: the newest errors and warnings, each with a button to the code it names, everything that can
// be changed on the phone (CodeViewController.h), and the internal tests. It has a tab as long as the programming menu is not hidden
// (Console.h).

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodePageViewController : VIaPageViewController
// The internal tests over `root`, which must be on screen. Nothing happens without the developer code.
- (void)openTestsOver:(UIViewController*)root running:(BOOL)runAll done:(nullable void (^)(void))done;
@end

NS_ASSUME_NONNULL_END
