#pragma once

// Base of the app's pages: a dark scrolling column with a title header. Subclasses add cards to `content`. A page that is presented over
// others has a button that closes it.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaPageViewController : UIViewController
@property(nonatomic, readonly) UIStackView* content;
@property(nonatomic, readonly) UIScrollView* scroll;
// Makes the content from the state of things. Called every time the page comes on screen.
- (void)rebuild;
// For a page that shows what changes by itself: all of that as one text. It is asked for once a second while the page is on screen, and the
// page is rebuilt when it has changed.
- (nullable NSString*)watched;
- (void)lookNow;  // asks for it at once, when a notification says that something has changed
// Replaces everything in `content` with the header.
- (void)resetContentWithTitle:(NSString*)title subtitle:(nullable NSString*)subtitle logo:(BOOL)logo;
- (void)share:(id)item from:(UIView*)sender;
@end

NS_ASSUME_NONNULL_END
