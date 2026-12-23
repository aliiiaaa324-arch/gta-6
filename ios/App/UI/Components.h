#pragma once

// Reusable building blocks: card, chip, gradient button, status/key-value rows.

#import <UIKit/UIKit.h>

#import "Theme.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaCardView : UIView
@property(nonatomic, readonly) UIStackView* stack;  // add the card's content here
@property(nonatomic, readonly, copy, nullable) NSString* title;  // as given (the header draws it in capitals); lets a test or a screenshot find a card
- (instancetype)initWithTitle:(nullable NSString*)title symbol:(nullable NSString*)symbol;
@end

@interface VIaChipView : UIView
+ (instancetype)chip:(NSString*)text symbol:(nullable NSString*)symbol status:(VIaStatus)status;
@end

typedef NS_ENUM(NSInteger, VIaButtonStyle) { VIaButtonStylePrimary, VIaButtonStyleSecondary, VIaButtonStyleDestructive, VIaButtonStylePlay };

@interface VIaGradientButton : UIButton
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style;
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView* button))tapped;
@end

@interface VIaRows : NSObject
// A line with a state icon, a text and an optional grey detail underneath.
+ (UIView*)status:(VIaStatus)state text:(NSString*)text detail:(nullable NSString*)detail;
// `key ........ value`
+ (UIView*)key:(NSString*)key value:(NSString*)value;
+ (UILabel*)caption:(NSString*)text;
+ (UIView*)separator;
// A small button with text only, for the end of a line.
+ (UIButton*)link:(NSString*)title tapped:(void (^)(UIView* button))tapped;
+ (UISegmentedControl*)choice:(NSArray<NSString*>*)names selected:(NSInteger)selected changed:(void (^)(NSInteger index))changed;
// `title` with a switch at the end.
+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL on))changed;
@end

NS_ASSUME_NONNULL_END
