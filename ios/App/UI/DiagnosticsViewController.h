#pragma once

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Device tab: readiness checklist, the engine self-test, live device facts, and the in-app log.
@interface VIaDiagnosticsViewController : VIaPageViewController
// Starts the engine self-test as if its button had been tapped (the Simulator screenshot run calls this).
- (void)runEngineSelfTest;
@end

NS_ASSUME_NONNULL_END
