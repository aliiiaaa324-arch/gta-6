#pragma once

// Colours, fonts and small helpers shared by every GTA VI Port screen.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaStatus) { VIaStatusOK, VIaStatusWarn, VIaStatusBad, VIaStatusInfo };

@interface VIaTheme : NSObject
+ (UIColor*)hex:(uint32_t)rgb alpha:(CGFloat)a;
+ (UIColor*)background;
+ (UIColor*)card;
+ (UIColor*)cardRaised;
+ (UIColor*)stroke;
+ (UIColor*)textPrimary;
+ (UIColor*)textSecondary;
+ (UIColor*)accentA;  // violet
+ (UIColor*)accentB;  // cyan
+ (UIColor*)ok;
+ (UIColor*)warn;
+ (UIColor*)bad;
+ (UIColor*)colorForStatus:(VIaStatus)s;
+ (NSString*)symbolForStatus:(VIaStatus)s;
+ (UIFont*)font:(CGFloat)size weight:(UIFontWeight)w;
+ (UIFont*)mono:(CGFloat)size;
+ (NSString*)formatBytes:(uint64_t)bytes;
@end

NS_ASSUME_NONNULL_END
