#pragma once

// What a person changed in one text (CodeDiff.h): new lines in green, lines that are gone in red, with those around them. A tap on a line
// opens the editor there. One button takes the text back to the original, and then the changes back in.

#import <UIKit/UIKit.h>

#include "CodeEdits.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCodeChangesViewController : UIViewController
// `text`: as it stands in the editor this was opened from, which has buttons of its own; nil: as it is saved.
- (instancetype)initWithCode:(const via::app::CodeRef&)ref text:(nullable NSString*)text openLine:(void (^)(size_t line))openLine;
#if TARGET_OS_SIMULATOR
- (void)backTapped;  // for the screenshot run
#endif
@end

NS_ASSUME_NONNULL_END
