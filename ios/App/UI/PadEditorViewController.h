#pragma once

// The on-screen buttons on a screen of their own, to be moved, made larger or smaller, hidden, or given another input: for walking and for
// driving. Every change is kept at once.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaPadEditorViewController : UIViewController
+ (void)editOver:(UIViewController*)page done:(nullable void (^)(VIaPadEditorViewController* editor))shown;
@property(nonatomic, copy, nullable) void (^closed)(void);
- (void)choose:(NSString*)button size:(double)scale;  // 0: as it is
@end

NS_ASSUME_NONNULL_END
