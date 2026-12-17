#pragma once

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Device tab: readiness checklist, the engine self-test, live device facts, and the in-app log.
@interface VIaDiagnosticsViewController : VIaPageViewController
// Starts the engine self-test as if its button had been tapped (the Simulator screenshot run calls this).
- (void)runEngineSelfTest;
// Screenshot run only (RootViewController, -via-jit-standin 1): the same as tapping the JIT card's Prepare button.
- (void)prepareJitForScreenshot;
@end

NS_ASSUME_NONNULL_END
