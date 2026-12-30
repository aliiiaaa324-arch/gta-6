#pragma once

// The game's shaders, made on this phone from the game's own files (ShaderMaker/): listed when a game is added, made while the app is open,
// and those a running game asks for before all others. Then the texture profile. What a game folder brings along (Scan::brings_shaders,
// Scan::texture_profile) is used as it is. Main queue only.

#import <Foundation/Foundation.h>

#include "SetupChecks.h"

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaShadersDidChange;  // another state; the counts change without it

std::string VIaStartPython();  // the first call takes about a second; from any thread; "": it runs

@interface VIaShaders : NSObject
+ (instancetype)shared;
- (via::app::OwnShaders)state;
- (via::app::OwnTextures)textures;
- (nullable NSString*)timeLeft;  // "12 minutes" at the speed of the last ones; nil: not known yet, or nothing is being made
// Remembered, but not when it comes from an error (state.error). A running game still gets what it asks for.
@property(nonatomic) BOOL paused;

// Lists the present game's shaders and makes its texture profile, unless that is done. `done` gets NO when the shaders cannot be listed or
// the game was removed meanwhile.
- (void)prepareThen:(void (^)(BOOL ok))done;

// The folder of translated shaders the engine starts with; nil: there are none.
- (nullable NSString*)folderFor:(const via::app::Scan&)game;
- (nullable NSString*)textureProfile;  // of the present game
- (void)startsWithItsShaders:(BOOL)game;  // before the engine does; NO: the frame test, which has its own
- (void)gameEnded;
- (void)deleteAll;   // to get the space back

// The changed scripts of the code pages (CodeDesk.h, scriptTable) run from now on. The shaders that could not be made get another try, those
// that a running game asked for at once. `said`: -[VIaCodeDesk useNow:said:].
- (void)useScripts:(nullable void (^)(NSString* sentence, BOOL ok))said;
@end

NS_ASSUME_NONNULL_END
