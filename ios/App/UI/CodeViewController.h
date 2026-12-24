#pragma once

// The code screens of the developer build: the list of everything that can be changed on the phone (CodeDesk.h), the editor of one text, and
// what is changed in it (CodeChangesViewController.h). They open over whatever is on screen, a running game included, and the console
// (Console.h) shrinks to its button meanwhile. A text with unsaved changes stays open: then these do nothing but say so.

#import <UIKit/UIKit.h>

#include "CodeEdits.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodeScreens : NSObject
+ (void)openList:(nullable NSString*)search;
+ (void)openGroup:(via::app::CodeRef::Kind)kind;  // the list of that kind alone
// The editor at a line (0: the first). A setting's name opens the settings at the line that sets it.
+ (void)openCode:(const via::app::CodeRef&)ref;
+ (void)openChanges:(const via::app::CodeRef&)ref;
#if TARGET_OS_SIMULATOR
// For the screenshot run: types into the editor that is open, at its cursor, and presses a button of the screen on top: check, save,
// changes, original.
+ (void)typeText:(NSString*)text;
+ (void)press:(NSString*)button;
#endif
@end

NS_ASSUME_NONNULL_END
