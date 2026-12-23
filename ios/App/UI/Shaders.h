#pragma once

// The game's shaders, made on this phone from the game's own files (ShaderMaker/): listed when a game is added, made while the app is open,
// and those a running game asks for before all others. A game folder that brings its shaders (Scan::brings_shaders) is used as it is.
// Main queue only.

#import <Foundation/Foundation.h>

#include "SetupChecks.h"

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaShadersDidChange;  // another state; the counts change without it

@interface VIaShaders : NSObject
+ (instancetype)shared;
- (via::app::OwnShaders)state;
- (nullable NSString*)timeLeft;  // "12 minutes" at the speed of the last ones; nil: not known yet, or nothing is being made
// Remembered, but not when it comes from an error (state.error). A running game still gets what it asks for.
@property(nonatomic) BOOL paused;

// Lists the present game's shaders, unless that is done. `done` gets NO when that failed or the game was removed meanwhile.
- (void)prepareThen:(void (^)(BOOL ok))done;

// The folder of translated shaders the engine starts with; nil: there are none.
- (nullable NSString*)folderFor:(const via::app::Scan&)game;
- (void)gameStarts;  // before the engine does
- (void)gameEnded;
- (void)deleteAll;   // to get the space back
@end

NS_ASSUME_NONNULL_END
