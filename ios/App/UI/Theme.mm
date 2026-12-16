#import "Theme.h"

@implementation VIaTheme
+ (UIColor*)hex:(uint32_t)rgb alpha:(CGFloat)a {
    return [UIColor colorWithRed:((rgb >> 16) & 0xff) / 255.0 green:((rgb >> 8) & 0xff) / 255.0
                            blue:(rgb & 0xff) / 255.0 alpha:a];
}
+ (UIColor*)background { return [self hex:0x0A0C12 alpha:1]; }
+ (UIColor*)card { return [self hex:0x141824 alpha:1]; }
+ (UIColor*)cardRaised { return [self hex:0x1D2333 alpha:1]; }
+ (UIColor*)stroke { return [UIColor colorWithWhite:1 alpha:0.08]; }
+ (UIColor*)textPrimary { return UIColor.whiteColor; }
+ (UIColor*)textSecondary { return [UIColor colorWithWhite:1 alpha:0.58]; }
+ (UIColor*)accentA { return [self hex:0x7C5CFF alpha:1]; }
+ (UIColor*)accentB { return [self hex:0x00C2FF alpha:1]; }
+ (UIColor*)ok { return [self hex:0x3DDC97 alpha:1]; }
+ (UIColor*)warn { return [self hex:0xFFB020 alpha:1]; }
+ (UIColor*)bad { return [self hex:0xFF5C6C alpha:1]; }

+ (UIColor*)colorForStatus:(VIaStatus)s {
    switch (s) {
    case VIaStatusOK: return [self ok];
    case VIaStatusWarn: return [self warn];
    case VIaStatusBad: return [self bad];
    case VIaStatusInfo: return [self accentB];
    }
}
+ (NSString*)symbolForStatus:(VIaStatus)s {
    switch (s) {
    case VIaStatusOK: return @"checkmark.circle.fill";
    case VIaStatusWarn: return @"exclamationmark.triangle.fill";
    case VIaStatusBad: return @"xmark.octagon.fill";
    case VIaStatusInfo: return @"info.circle.fill";
    }
}
+ (UIFont*)font:(CGFloat)size weight:(UIFontWeight)w { return [UIFont systemFontOfSize:size weight:w]; }
+ (UIFont*)mono:(CGFloat)size { return [UIFont monospacedSystemFontOfSize:size weight:UIFontWeightRegular]; }

+ (NSString*)formatBytes:(uint64_t)bytes {
    const double gib = bytes / double(1ull << 30);
    if (gib >= 1.0) return [NSString stringWithFormat:@"%.1f GiB", gib];
    return [NSString stringWithFormat:@"%.1f MiB", bytes / double(1ull << 20)];
}
@end
