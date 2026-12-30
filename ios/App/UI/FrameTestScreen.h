#pragma once

// The frame test: a program of our own (tools/ios/test_title, scene=load) runs through the whole engine in the place of a game, for about
// half a minute over the whole screen. FrameTest.h has its numbers. The app closes after it, because the engine starts once in a launch.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaFrameTestDidChange;

@interface VIaFrameTest : NSObject
+ (UIView*)rowOn:(UIViewController*)page;   // for the settings page, with the numbers of the last test
+ (NSString*)state;                         // another one whenever that row is
+ (void)startOver:(UIViewController*)page;  // turns JIT on where it is off, then starts
@end

NS_ASSUME_NONNULL_END
