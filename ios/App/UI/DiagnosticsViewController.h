#pragma once

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Device tab: readiness checklist, the engine self-test, live device facts, and the in-app log.
@interface VIaDiagnosticsViewController : VIaPageViewController
// What the developer checks ask about the game in the Library (set by the root controller; see VIaGameFactsBlock in DevTestCases.h).
// Asked on the main queue.
@property(nonatomic, copy, nullable) NSDictionary<NSString*, id>* _Nonnull (^gameFacts)(void);
// Opens the developer page (the internal tests) over the tabs. `runAll` starts the whole suite as soon as it is on screen, and `done`
// is called when that run has finished (the Simulator screenshot run uses both).
- (void)openDeveloperTestsRunning:(BOOL)runAll done:(nullable void (^)(void))done;
// Starts the engine self-test as if its button had been tapped (the Simulator screenshot run calls this).
- (void)runEngineSelfTest;
// Screenshot run only (RootViewController, -via-jit-standin 1): the same as tapping the JIT card's Prepare button.
- (void)prepareJitForScreenshot;
@end

NS_ASSUME_NONNULL_END
