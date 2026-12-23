#pragma once

// The developer console: the list of every error, warning and line of output (ConsoleFeed.h), over every screen of the app, the game
// included. Developer build only, and there it opens with the app, without the developer code. It is shown, shrunk to a round button that
// carries the number of errors, or off, which takes the Code page away as well; the header of the list, the button, the menu over the game,
// the Code page and the Settings page switch it, and the choice is remembered.
//
// A line about code that can be changed on the phone has a link to it (CodeViewController.h), and the field at the lower end of the list
// takes commands (CodeEdits.h, parse_command; "help" lists them).

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaConsoleState) { VIaConsoleShown, VIaConsoleButton, VIaConsoleOff };

extern NSNotificationName const VIaConsoleDidChange;  // on the main queue: the state, or the place the list covers

@interface VIaConsole : NSObject
@property(class, nonatomic) VIaConsoleState state;  // always VIaConsoleOff in the normal build
@property(class, nonatomic) BOOL small;             // the list waits behind its button, until that is tapped or this ends
+ (CGFloat)coveredBottomOf:(UIView*)view;           // how much of the lower end of `view` the list covers
#if TARGET_OS_SIMULATOR
+ (void)runCommand:(NSString*)typed;                // for the screenshot run
#endif
@end

// The app's window in the developer build. It keeps the console above the app's own screens and below the dialogs of iOS (alerts, file
// picker, share sheet), whose buttons must stay reachable.
@interface VIaConsoleWindow : UIWindow
@end

NS_ASSUME_NONNULL_END
