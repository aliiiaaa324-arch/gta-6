#pragma once

// Developer options: for the person who builds and tests this app. A player never sees them, and cannot switch them on.
//
// There are two builds of the app (the same binary; tools/ios/make_variants.py writes the one Info.plist key that tells them apart):
//   the NORMAL build   (VIADeveloperBuild false or missing): no developer options at all. Seven taps do nothing, no question for a
//                      code is ever asked, the Device tab has no developer card, and the Simulator launch arguments are ignored.
//   the DEVELOPER build (VIADeveloperBuild true): the options below, still behind the code. It says so on the Library page (a chip),
//                      and the Device tab always has the developer card: the way in (a button that asks for the code) while the options
//                      are off, and the way to the internal tests while they are on.
//
// In the developer build they are off in a fresh install. Seven taps in a row on the title of the first page (each within 1.5 seconds of the one before)
// ask for the developer code, and only the right code turns them on; the same seven taps turn them off again, with no code. While
// they are on, the Device tab has a card with the way to the internal tests (DeveloperViewController.h). The switch is kept in the
// app's settings.
//
// The code is known to the person who built the app: the source holds only a salted, slow hash of it (DevCode.h, UI/DevCode.inc), so
// it cannot be read from the repository or the app. Five wrong tries in a row make the app wait before it asks again, longer each
// time. The Simulator screenshot run sets the switch for one launch with -via-developer 1; that exists in Simulator builds only.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaDeveloperModeDidChange;  // posted on the main queue when the switch changes

@interface VIaDeveloperMode : NSObject
// Which build this is: YES for the developer build, NO for the normal one (Info.plist key VIADeveloperBuild, a real boolean).
+ (BOOL)isDeveloperBuild;
// The developer options are on: only ever YES in the developer build, after the right code.
+ (BOOL)enabled;
+ (void)setEnabled:(BOOL)on;
// Seven taps on `view`: off when the options are on, and otherwise the question for the code (a short banner says what happened).
+ (void)attachUnlockTo:(UIView*)view;
// The question for the code, over what is on screen in `window`. A right code turns the options on, a wrong one counts as a failed try.
+ (void)requestUnlockInWindow:(nullable UIWindow*)window;
@end

NS_ASSUME_NONNULL_END
