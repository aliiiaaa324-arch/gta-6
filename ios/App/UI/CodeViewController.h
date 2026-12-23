#pragma once

// The code screens of the developer build: the list of everything that can be changed on the phone (CodeDesk.h), and the editor of one text.
// They open over whatever is on screen, a running game included, and the console (Console.h) shrinks to its button meanwhile.

#import <UIKit/UIKit.h>

#include "CodeEdits.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodeScreens : NSObject
+ (void)openList:(nullable NSString*)search;
// The editor at a line (0: the first). A setting's name opens the settings at the line that sets it.
+ (void)openCode:(const via::app::CodeRef&)ref;
#if TARGET_OS_SIMULATOR
// For the screenshot run: puts a text into the editor that is open, and presses its Check or Save button.
+ (void)typeText:(NSString*)text;
+ (void)press:(NSString*)button;
#endif
@end

NS_ASSUME_NONNULL_END
