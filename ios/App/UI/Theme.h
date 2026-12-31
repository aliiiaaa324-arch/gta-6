#pragma once

// Colours, fonts and small helpers shared by every screen of the app. The look is plain: black, cream words, one
// typeface, and one strong colour for each page.

#import <UIKit/UIKit.h>

#include "AppName.h"

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaStatus) { VIaStatusOK, VIaStatusWarn, VIaStatusBad, VIaStatusInfo };

typedef NS_ENUM(NSInteger, VIaAccent) { VIaAccentPlay, VIaAccentSettings, VIaAccentControls, VIaAccentSupport, VIaAccentCode };

@interface VIaTheme : NSObject
@property(class, nonatomic) VIaAccent accent;  // the page on screen, whose colour the views made from now on have
+ (UIColor*)hex:(uint32_t)rgb alpha:(CGFloat)a;
+ (UIColor*)background;
+ (UIColor*)card;
+ (UIColor*)cardRaised;
+ (UIColor*)stroke;         // thin lines between rows
+ (UIColor*)border;         // of a button
+ (UIColor*)textPrimary;    // cream
+ (UIColor*)textLight;      // of running text
+ (UIColor*)textSecondary;  // lilac grey
+ (UIColor*)ink;            // on a cream surface
+ (UIColor*)accentA;        // the colour of the page, as a surface
+ (UIColor*)accentB;        // the same for words and icons
+ (UIColor*)ok;
+ (UIColor*)warn;
+ (UIColor*)bad;
+ (UIColor*)colorForStatus:(VIaStatus)s;
+ (NSString*)symbolForStatus:(VIaStatus)s;

+ (CGFloat)unit;  // of every size on these screens: 1 on a phone 375 points high in landscape, 1.17 on a Pro Max
+ (UIFont*)font:(CGFloat)size weight:(UIFontWeight)w;  // running text (Hanken Grotesk)
+ (UIFont*)display:(CGFloat)size;                      // headings, buttons and menus
+ (UIFont*)heavy:(CGFloat)size;                        // the name and the largest words
+ (NSAttributedString*)heading:(NSString*)text size:(CGFloat)size color:(UIColor*)color;
+ (UIFont*)mono:(CGFloat)size;
+ (NSString*)formatBytes:(uint64_t)bytes;
@end

NS_ASSUME_NONNULL_END
