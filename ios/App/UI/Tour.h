#pragma once

// For a film of the app in the iOS Simulator (-via-tour FILE, ios-video.yml): walks through the real pages by a script.
// Everything runs `slow` times slower (-via-tour-slow N), so that the film, played that much faster, is smooth on any Mac.
//
// The script has one step a line, seconds as in the finished film:
//   wait SECONDS              tab NAME                  the last thing of that name: the bar at the top
//   tap NAME                  flip NAME                 a switch by its title
//   pick TITLE=LABEL          an option of the table    slide NAME=PART   a slider, 0 to 1
//   scroll POINTS             from where the page is    touch NAME        shown only: iOS keeps some things to real fingers
//   back                      closes what is on top     import PATH       a ZIP or RAR through the real import
//   shaders                   waits until they are made game, menu        the game screen, the menu over it
//   jit needs|working|ready   what a phone's app says about JIT, shown without an engine: for a film that explains the steps
//   say KEY                   nothing on the screen: a caption begins here
//   choose BUTTON             in the editor of the on-screen buttons       # a comment

#import "RootViewController.h"

#include "JitSetup.h"

NS_ASSUME_NONNULL_BEGIN

#if TARGET_OS_SIMULATOR
@interface VIaTour : NSObject
+ (void)run:(NSString*)path slow:(double)slow over:(VIaRootViewController*)root;
// Leaves in Documents tour-done.txt and tour-marks.txt: when each step began, in seconds of the finished film.
+ (void)showJitIn:(via::app::JitFacts&)facts;  // as the script has it; untouched without a `jit` step
@end
#endif

NS_ASSUME_NONNULL_END
