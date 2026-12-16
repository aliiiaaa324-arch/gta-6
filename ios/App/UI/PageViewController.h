#pragma once

// Base of the tab pages: a dark scrolling column with a title header. Subclasses add cards to `content`.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaPageViewController : UIViewController
@property(nonatomic, readonly) UIStackView* content;
@property(nonatomic, readonly) UIScrollView* scroll;
// Replaces everything in `content` with the header (and returns), so a page can rebuild itself from its state.
- (void)resetContentWithTitle:(NSString*)title subtitle:(nullable NSString*)subtitle logo:(BOOL)logo;
@end

NS_ASSUME_NONNULL_END
