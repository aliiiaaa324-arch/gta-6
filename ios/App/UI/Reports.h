#pragma once

// Sends the log to the project's Discord channel when something went wrong: a game that ended badly (at the next opening, when it took the
// app with it), one that prints errors while it runs, and errors of the app itself. The channel's webhook is the Info.plist key VIALogWebhook, which only a build for the phone
// has (tools/ios/make_variants.py); without it nothing here does anything. It is on from the start: a note on the screen says so before the
// first report, and Support, Help has the switch. Folders and the player's name are taken out.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaReports : NSObject
+ (void)startOver:(UIViewController*)root;
@property(class, nonatomic, readonly) BOOL possible;  // this build has a channel
@property(class, nonatomic) BOOL allowed;
@end

NS_ASSUME_NONNULL_END
