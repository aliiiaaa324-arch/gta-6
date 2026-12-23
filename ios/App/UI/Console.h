#pragma once

// The developer console: the list of every error, warning and line of output (ConsoleFeed.h), over every screen of the app, the game
// included. Developer build only, and there it opens with the app, without the developer code. It is shown, shrunk to a round button that
// carries the number of errors, or off; the header of the list, the button, the game's pause menu and the Device tab switch it, and the
// choice is remembered.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaConsoleState) { VIaConsoleShown, VIaConsoleButton, VIaConsoleOff };

extern NSNotificationName const VIaConsoleDidChange;  // on the main queue: the state, or the place the list covers

@interface VIaConsole : NSObject
@property(class, nonatomic) VIaConsoleState state;  // always VIaConsoleOff in the normal build
+ (CGFloat)coveredBottomOf:(UIView*)view;           // how much of the lower end of `view` the list covers
@end

// The app's window in the developer build. It keeps the console above the app's own screens and below the dialogs of iOS (alerts, file
// picker, share sheet), whose buttons must stay reachable.
@interface VIaConsoleWindow : UIWindow
@end

NS_ASSUME_NONNULL_END
