#pragma once

// Reusable building blocks: the rows of a list, buttons, slanted surfaces of colour.

#import <UIKit/UIKit.h>

#import "Theme.h"

NS_ASSUME_NONNULL_BEGIN

// A group of rows under a heading, or under a line alone.
@interface VIaCardView : UIView
@property(nonatomic, readonly) UIStackView* stack;  // add the card's content here
@property(nonatomic, readonly, copy, nullable) NSString* title;  // as given (the header draws it in capitals); lets a test or a screenshot find a card
- (instancetype)initWithTitle:(nullable NSString*)title symbol:(nullable NSString*)symbol;
@end

@interface VIaChipView : UIView
+ (instancetype)chip:(NSString*)text symbol:(nullable NSString*)symbol status:(VIaStatus)status;
@end

typedef NS_ENUM(NSInteger, VIaButtonStyle) {
    VIaButtonStylePrimary,      // cream, with a slanted end
    VIaButtonStyleSecondary,    // a border
    VIaButtonStyleDestructive,  // the same in red
    VIaButtonStylePlay,         // the primary one, larger
    VIaButtonStyleChosen,       // no border, orange: what is chosen among buttons of a list
};

@interface VIaButton : UIButton
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style;
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(nullable NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView* button))tapped;
@property(nonatomic) BOOL waiting;  // an activity indicator in the symbol's place
@end

// A surface of strong colours with a slanted side; the lines in it run along that side.
typedef NS_ENUM(NSInteger, VIaColors) { VIaColorsSunset, VIaColorsNeon, VIaColorsLagoon, VIaColorsViolet, VIaColorsEmber, VIaColorsPalm };
@interface VIaColorView : UIView
- (instancetype)initWithColors:(VIaColors)colors;
@property(nonatomic) VIaColors colors;
@property(nonatomic) CGFloat slantLeft;   // how much farther to the left that side ends at the bottom than at the top
@property(nonatomic) CGFloat slantRight;
@property(nonatomic) CGFloat shade;       // 0 to 1: darkened, for text over it
@property(nonatomic) BOOL shadeFromLeft;  // more of it at the left end
@end

// Names beside each other, in capitals, with a line under the chosen one.
@interface VIaNameRow : UIView
@property(nonatomic) CGFloat size, gap;
@property(nonatomic, copy) NSArray<NSString*>* names;
@property(nonatomic) NSInteger chosen;           // -1: none
@property(nonatomic, copy) void (^tapped)(NSInteger i);
- (void)setCount:(NSUInteger)n of:(NSInteger)i;  // a small number behind a name, 0: none
- (CGFloat)width;
@end

@interface VIaRows : NSObject
// A line of a list: a title, a grey text under it, and at the end what is to be pressed. All rows end in the same column.
+ (UIView*)row:(NSString*)title detail:(nullable NSString*)detail end:(nullable UIView*)end;
// A bordered button for the end of a line. With `values` a press opens the choice among them.
+ (UIButton*)button:(NSString*)title tapped:(void (^)(UIView* button))tapped;
+ (UIButton*)button:(NSString*)title values:(NSArray<NSString*>*)values selected:(NSInteger)selected changed:(void (^)(NSInteger index))changed;
// A line with a state icon, a text and an optional grey detail underneath.
+ (UIView*)status:(VIaStatus)state text:(NSString*)text detail:(nullable NSString*)detail;
// `key ........ value`
+ (UIView*)key:(NSString*)key value:(NSString*)value;
+ (UILabel*)caption:(NSString*)text;
+ (UILabel*)label:(NSString*)text size:(CGFloat)size weight:(UIFontWeight)weight color:(UIColor*)color;  // as many lines as it takes
+ (UIView*)separator;
// A small button with text only, for the end of a line.
+ (UIButton*)link:(NSString*)title tapped:(void (^)(UIView* button))tapped;
+ (UISegmentedControl*)choice:(NSArray<NSString*>*)names selected:(NSInteger)selected changed:(void (^)(NSInteger index))changed;
// `title` with On or Off at the end.
+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL on))changed;
+ (UIView*)toggle:(NSString*)title detail:(nullable NSString*)detail on:(BOOL)on changed:(void (^)(BOOL on))changed;
// `title` with a slider at the end; `text` names a value beside it.
+ (UIView*)slider:(NSString*)title detail:(nullable NSString*)detail from:(double)least to:(double)most value:(double)value
             text:(NSString* (^)(double value))text changed:(void (^)(double value))changed;
@end

NS_ASSUME_NONNULL_END
