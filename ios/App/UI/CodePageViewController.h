#pragma once

// The programming page of the developer build: the newest errors and warnings, of which each opens the code it names and can be copied with
// that code to somebody who helps; what is changed; everything that can be changed on the phone (CodeViewController.h); the internal tests.
// It has a tab as long as the programming menu is not hidden (Console.h).

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodePageViewController : VIaPageViewController
// The internal tests over `root`, which must be on screen. Nothing happens without the developer code.
- (void)openTestsOver:(UIViewController*)root running:(BOOL)runAll done:(nullable void (^)(void))done;
#if TARGET_OS_SIMULATOR
- (void)takeFixes:(NSString*)message;  // for the screenshot run: what "Paste a fix" does with the copied text
#endif
@end

NS_ASSUME_NONNULL_END
