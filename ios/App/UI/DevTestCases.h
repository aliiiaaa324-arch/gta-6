#pragma once

// The checks of the developer suite (ios/App/DevTests.h is the runner). Each one asks the phone it runs on: nothing is assumed, and a
// check that cannot run on this build or this device says "skip" with the reason; it never reports a pass for what it did not do.

#import <UIKit/UIKit.h>

#include <vector>

#include "DevTests.h"

NS_ASSUME_NONNULL_BEGIN

// What the checks need that the system does not tell them: the game the Library holds (read on the main queue), and the window the
// frame-pacing check shows its small preview in. Keys of the game facts: present, ready, incomplete (BOOL), package, executable,
// shaders (the translated shader folder; missing when there is none), shaderHashes (BOOL), shaderIndexBytes (NSNumber) and problems
// (NSArray<NSString*>).
typedef NSDictionary<NSString*, id>* _Nonnull (^VIaGameFactsBlock)(void);
typedef UIWindow* _Nullable (^VIaWindowBlock)(void);

// The checks in the order the screen shows them. Every check runs on a background queue (never the main one).
std::vector<via::app::dev::Case> VIaDeviceCases(VIaGameFactsBlock gameFacts, VIaWindowBlock window);

NS_ASSUME_NONNULL_END
