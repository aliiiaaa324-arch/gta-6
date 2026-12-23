#pragma once

// The checks of the developer suite (ios/App/DevTests.h is the runner). Each one asks the phone it runs on: nothing is assumed, and a
// check that cannot run on this build or this device says "skip" with the reason; it never reports a pass for what it did not do.

#import <UIKit/UIKit.h>

#include <vector>

#include "DevTests.h"

NS_ASSUME_NONNULL_BEGIN

typedef UIWindow* _Nullable (^VIaWindowBlock)(void);  // the frame-pacing check shows its small preview in it

// The checks in the order the screen shows them. Every check runs on a background queue (never the main one).
std::vector<via::app::dev::Case> VIaDeviceCases(VIaWindowBlock window);

NS_ASSUME_NONNULL_END
