#pragma once

// Colours, fonts and small helpers shared by every Pocket VI screen. The look is that of BareMetal VI's launcher on an iPhone, on black:
// condensed capitals, cream and orange, slanted edges, and colours that are surfaces only.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaStatus) { VIaStatusOK, VIaStatusWarn, VIaStatusBad, VIaStatusInfo };

@interface VIaTheme : NSObject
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
+ (UIColor*)accentA;        // orange: what is chosen
+ (UIColor*)accentB;        // the same, lighter: links and icons
+ (UIColor*)ok;
+ (UIColor*)warn;
+ (UIColor*)bad;
+ (UIColor*)colorForStatus:(VIaStatus)s;
+ (NSString*)symbolForStatus:(VIaStatus)s;

+ (CGFloat)unit;  // of every size on these screens: 1 on a phone 375 points high in landscape, 1.17 on a Pro Max
+ (UIFont*)font:(CGFloat)size weight:(UIFontWeight)w;  // running text (Hanken Grotesk)
+ (UIFont*)display:(CGFloat)size;                      // headings, buttons and menus, in capitals (Antonio)
+ (NSAttributedString*)heading:(NSString*)text size:(CGFloat)size color:(UIColor*)color;  // in capitals, a little spaced
+ (UIFont*)mono:(CGFloat)size;
+ (NSString*)formatBytes:(uint64_t)bytes;
@end

NS_ASSUME_NONNULL_END
