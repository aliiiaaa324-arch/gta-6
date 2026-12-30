#pragma once

// For a film of the app in the iOS Simulator (-via-tour FILE, ios-video.yml): walks through the real pages by a script, with a dot where a
// finger would be. Everything runs `slow` times slower (-via-tour-slow N), so that the film, played that much faster, is smooth on any Mac.
//
// The script has one step a line, seconds as in the finished film:
//   wait SECONDS              tab NAME                  the last thing of that name: the bar at the top
//   tap NAME                  flip NAME                 a switch by its title
//   pick TITLE=LABEL          an option of the table    slide NAME=PART   a slider, 0 to 1
//   scroll POINTS             from where the page is    touch NAME        shown only: iOS keeps some things to real fingers
//   back                      closes what is on top     import PATH       a ZIP or RAR through the real import
//   shaders                   waits until they are made game, menu        the game screen, the menu over it
//   choose BUTTON             in the editor of the on-screen buttons       # a comment

#import "RootViewController.h"

NS_ASSUME_NONNULL_BEGIN

#if TARGET_OS_SIMULATOR
@interface VIaTour : NSObject
+ (void)run:(NSString*)path slow:(double)slow over:(VIaRootViewController*)root;  // leaves tour-done.txt in Documents
@end
#endif

NS_ASSUME_NONNULL_END
