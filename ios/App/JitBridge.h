#pragma once

// The app's side of the engine's code memory (ios/STATUS.md, "JIT on a phone with TXM"). It reads the facts (the phone, the system's
// code-signing flag, what the engine says about its arena), lets JitSetup.h decide, asks the engine to prepare the arena, and opens
// StikDebug, the tool that attaches the debugger. Objective-C++ because the decisions are C++ values.
//
// The rule the rest of the app follows: nothing starts the engine (self-test, title) until engineMayStart is true.

#import <Foundation/Foundation.h>

#include "JitSetup.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaJit : NSObject

// Once, at launch: tells the engine where to keep the marker of its first-run probe, which also finds out whether the last launch ended
// inside that probe.
+ (void)startup;

// The facts of this moment. Nothing is cached: the debugger can come and go, the engine's state moves while it works.
+ (via::app::JitFacts)facts;
+ (via::app::JitAdvice)advice;
+ (BOOL)engineMayStart;

// The engine is waiting for the debugger or preparing the pages (a call of +prepare: has not finished).
+ (BOOL)busy;

// Whether StikDebug is installed (its link scheme answers). NO as well when iOS does not say.
+ (BOOL)stikDebugInstalled;

// Makes the code memory ready on a background queue: on a phone with TXM the two-mapping arena whose pages the debugger prepares (it waits
// up to five minutes for the debugger, which is the time to switch to StikDebug and back), in the Simulator the stand-in without a
// debugger. `completion` runs on the main queue with nil on success, otherwise the reason.
+ (void)prepare:(void (^)(NSString* _Nullable error))completion;

// Opens StikDebug with the link that asks it to attach to this process with its universal.js script. Main queue. `opened` is what iOS
// answered: NO when StikDebug is not installed.
+ (void)openStikDebug:(void (^_Nullable)(BOOL opened))completion;

// The paragraph for the copied report and for the head of the engine's run log, with the engine's own steps below it.
+ (NSString*)reportText;

@end

NS_ASSUME_NONNULL_END
