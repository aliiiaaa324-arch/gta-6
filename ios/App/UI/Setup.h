#pragma once

// What stands between the person and the game on this phone (SetupChecks.h): reads the facts, does what the buttons of the list offer, and
// takes one press of the Play button through all that is left to the game itself. Main queue only.

#import <UIKit/UIKit.h>

#import "Theme.h"

#include "SetupChecks.h"

NS_ASSUME_NONNULL_BEGIN

VIaStatus VIaStatusOf(via::app::Check::State state);

extern NSNotificationName const VIaSetupDidChange;  // something the checks look at has changed (those a phone changes by itself are not told)

@interface VIaSetup : NSObject
+ (instancetype)shared;
- (std::vector<via::app::Check>)checks;
- (void)readAgain;  // the free storage; the game's folder is looked at again as well
- (void)fix:(via::app::Check::Fix)fix from:(UIViewController*)page;
- (void)openStikDebug;
// Turns JIT on where it is off. `done` comes when the app is in front again, with the reason when it did not work.
- (void)jitThen:(void (^)(NSString* _Nullable error))done;

// Takes the steps that are left one after the other and starts the game when there is none; a second call stops that. It also stops at a
// step that comes to nothing, and before a game that would start without something the check found missing: that takes a press of its own.
- (void)goFrom:(UIViewController*)page;
@property(nonatomic, readonly) BOOL going;

@property(nonatomic, readonly, nullable) NSString* testReport;  // of the last engine test, of an earlier launch too
@property(nonatomic, readonly) BOOL testing;
@end

NS_ASSUME_NONNULL_END
