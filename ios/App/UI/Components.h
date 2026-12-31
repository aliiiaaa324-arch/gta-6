#pragma once

// Reusable building blocks: the rows of a list, buttons, names to choose from.

#import <UIKit/UIKit.h>

#import "Theme.h"

NS_ASSUME_NONNULL_BEGIN

// The logo (Resources/logo.png): all of it, or its word alone for where it stands small. As wide as it is at that height.
@interface VIaLogo : UIView
- (instancetype)initWithHeight:(CGFloat)height whole:(BOOL)whole;
@end

// A field with a group of rows in it, under a heading or without one.
@interface VIaCardView : UIView
@property(nonatomic, readonly) UIStackView* stack;  // add the card's content here
@property(nonatomic, readonly, copy, nullable) NSString* title;  // lets a test or a screenshot find a card
- (instancetype)initWithTitle:(nullable NSString*)title symbol:(nullable NSString*)symbol;
@end

typedef NS_ENUM(NSInteger, VIaButtonStyle) {
    VIaButtonStylePrimary,      // in the colour of the page
    VIaButtonStyleSecondary,    // grey
    VIaButtonStyleDestructive,  // red on grey
};

@interface VIaButton : UIButton
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style;
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView* button))tapped;
@property(nonatomic) BOOL waiting;  // an activity indicator in the symbol's place
@end

// Names beside each other, one of them chosen.
@interface VIaPills : UIView
@property(nonatomic, copy) NSArray<NSString*>* names;
@property(nonatomic) NSInteger chosen;  // -1: none
@property(nonatomic) BOOL onTrack;      // on a grey ground of their own
@property(nonatomic, copy) void (^tapped)(NSInteger i);
- (void)setCount:(NSUInteger)n of:(NSUInteger)i;  // beside that name, unless 0
@end

@interface VIaRows : NSObject
// A line of a list: a title, a grey text under it, and at the end what is to be pressed.
+ (UIView*)row:(NSString*)title detail:(nullable NSString*)detail end:(nullable UIView*)end;
// A button for the end of a line. With `values` a press opens the choice among them.
+ (UIButton*)button:(NSString*)title tapped:(void (^)(UIView* button))tapped;
+ (UIButton*)button:(NSString*)title values:(NSArray<NSString*>*)values selected:(NSInteger)selected changed:(void (^)(NSInteger index))changed;
// A line with a state icon, a text and an optional grey detail underneath.
+ (UIView*)status:(VIaStatus)state text:(NSString*)text detail:(nullable NSString*)detail;
// `key ........ value`
+ (UIView*)key:(NSString*)key value:(NSString*)value;
+ (UILabel*)caption:(NSString*)text;
+ (UILabel*)label:(NSString*)text size:(CGFloat)size weight:(UIFontWeight)weight color:(UIColor*)color;  // as many lines as it takes
+ (UIView*)separator;
+ (void)makeCard:(UIView*)v;  // gives it the ground and the round corners of a card
// A small button with text only, for the end of a line.
+ (UIButton*)link:(NSString*)title tapped:(void (^)(UIView* button))tapped;
+ (UISegmentedControl*)choice:(NSArray<NSString*>*)names selected:(NSInteger)selected changed:(void (^)(NSInteger index))changed;
// `title` with a switch at the end.
+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL on))changed;
+ (UIView*)toggle:(NSString*)title detail:(nullable NSString*)detail on:(BOOL)on changed:(void (^)(BOOL on))changed;
// `title` with a slider at the end; `text` names a value beside it.
+ (UIView*)slider:(NSString*)title detail:(nullable NSString*)detail from:(double)least to:(double)most value:(double)value
             text:(NSString* (^)(double value))text changed:(void (^)(double value))changed;
@end

NS_ASSUME_NONNULL_END
