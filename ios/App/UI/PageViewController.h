#pragma once

// Base of the app's pages, landscape: a heading, under it at the left the names of the page's sections over a slanted surface of colour, and
// beside them the list of the chosen one, which scrolls. A page without sections is one list. Subclasses add rows and cards to `content`. A
// page that is presented over others has a button that closes it.

#import <UIKit/UIKit.h>

#import "Components.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaPageViewController : UIViewController
@property(nonatomic, readonly) UIStackView* content;
@property(nonatomic, readonly) UIScrollView* scroll;
- (NSArray<NSString*>*)sections;  // none unless overridden
- (NSString*)sectionName;         // of the chosen one; "" without any
- (void)openSection:(NSString*)name;
- (VIaColors)colors;              // of the surface behind their names
// Makes the content from the state of things. Called every time the page comes on screen, and when another section is chosen.
- (void)rebuild;
// For a page that shows what changes by itself: all of that as one text. It is asked for once a second while the page is on screen, and the
// page is rebuilt when it has changed.
- (nullable NSString*)watched;
- (void)lookNow;  // asks for it at once, when a notification says that something has changed
// Replaces everything in `content`, and what stands above it: a title with a text beside it, or a view of the page's own, and at the end of
// that line a button or nothing.
- (void)resetContentWithTitle:(NSString*)title subtitle:(nullable NSString*)subtitle;
- (void)resetContentUnder:(UIView*)head end:(nullable UIView*)end;
- (NSArray<UIView*>*)addRows:(NSArray<UIView*>*)rows;  // to `content`, a line above each; what it returns can be hidden
- (void)share:(id)item from:(UIView*)sender;

+ (CGFloat)marginOf:(UIView*)view;  // from the screen's sides to the text
@end

NS_ASSUME_NONNULL_END
