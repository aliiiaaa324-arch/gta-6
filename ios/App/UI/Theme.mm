#import "Theme.h"

#import <CoreText/CoreText.h>

// A font of the bundle (Resources/Fonts, SIL Open Font License) at a weight between those it names.
static UIFont* BundledFont(NSString* file, CGFloat size, CGFloat weight) {
    static NSMutableDictionary<NSString*, id>* found;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ found = [NSMutableDictionary new]; });
    id descriptor;
    @synchronized(found) {
        descriptor = found[file];
        if (!descriptor) {
            NSURL* url = [NSBundle.mainBundle URLForResource:file withExtension:@"ttf"];
            NSArray* all = url ? CFBridgingRelease(CTFontManagerCreateFontDescriptorsFromURL((__bridge CFURLRef)url)) : nil;
            descriptor = found[file] = all.firstObject ?: NSNull.null;
        }
    }
    if (descriptor == NSNull.null) return nil;
    const CTFontDescriptorRef at_weight = CTFontDescriptorCreateCopyWithVariation((__bridge CTFontDescriptorRef)descriptor, (__bridge CFNumberRef) @(0x77676874), weight);  // 'wght'
    UIFont* font = CFBridgingRelease(CTFontCreateWithFontDescriptor(at_weight, size, nullptr));
    CFRelease(at_weight);
    return font;
}

static VIaAccent gAccent = VIaAccentPlay;
static const struct { uint32_t fill, text; } kAccents[] = {{0xFF4A1C, 0xFF8A66}, {0x1F6BFF, 0x7FB0FF}, {0x0FA863, 0x5FE0A4}, {0x8B3DFF, 0xBE97FF}, {0xE0245E, 0xFF85A8}};

@implementation VIaTheme
+ (UIColor*)hex:(uint32_t)rgb alpha:(CGFloat)a {
    return [UIColor colorWithRed:((rgb >> 16) & 0xff) / 255.0 green:((rgb >> 8) & 0xff) / 255.0
                            blue:(rgb & 0xff) / 255.0 alpha:a];
}
+ (UIColor*)background { return [self hex:0x0B0B0D alpha:1]; }
+ (UIColor*)card { return [self hex:0x17171B alpha:1]; }
+ (UIColor*)cardRaised { return [self hex:0x2A2A31 alpha:1]; }
+ (UIColor*)stroke { return [self hex:0x27272D alpha:1]; }
+ (UIColor*)border { return [self hex:0x45454E alpha:1]; }
+ (UIColor*)textPrimary { return [self hex:0xF7F3EC alpha:1]; }
+ (UIColor*)textLight { return [self hex:0xCBC8D1 alpha:1]; }
+ (UIColor*)textSecondary { return [self hex:0x9C99A3 alpha:1]; }
+ (UIColor*)ink { return [self hex:0x0B0B0D alpha:1]; }
+ (VIaAccent)accent { return gAccent; }
+ (void)setAccent:(VIaAccent)accent { gAccent = accent; }
+ (UIColor*)accentA { return [self hex:kAccents[gAccent].fill alpha:1]; }
+ (UIColor*)accentB { return [self hex:kAccents[gAccent].text alpha:1]; }
+ (UIColor*)ok { return [self hex:0x3DDC84 alpha:1]; }
+ (UIColor*)warn { return [self hex:0xFFB627 alpha:1]; }
+ (UIColor*)bad { return [self hex:0xFF5470 alpha:1]; }

+ (UIColor*)colorForStatus:(VIaStatus)s {
    switch (s) {
    case VIaStatusOK: return [self ok];
    case VIaStatusWarn: return [self warn];
    case VIaStatusBad: return [self bad];
    case VIaStatusInfo: return [self textSecondary];
    }
}
+ (NSString*)symbolForStatus:(VIaStatus)s {
    switch (s) {
    case VIaStatusOK: return @"checkmark.circle.fill";
    case VIaStatusWarn: return @"exclamationmark.circle.fill";
    case VIaStatusBad: return @"xmark.circle.fill";
    case VIaStatusInfo: return @"circle.dotted";
    }
}

+ (CGFloat)unit {
    const CGSize s = UIScreen.mainScreen.bounds.size;
    return MIN(s.width, s.height) / 375;
}
+ (UIFont*)font:(CGFloat)size weight:(UIFontWeight)w {
    const CGFloat weight = w >= UIFontWeightHeavy ? 800 : w >= UIFontWeightBold ? 700 : w >= UIFontWeightSemibold ? 600 : w >= UIFontWeightMedium ? 500 : 400;
    return BundledFont(@"HankenGrotesk", size, weight) ?: [UIFont systemFontOfSize:size weight:w];
}
+ (UIFont*)display:(CGFloat)size { return [self font:size weight:UIFontWeightBold]; }
+ (UIFont*)heavy:(CGFloat)size { return [self font:size weight:UIFontWeightHeavy]; }
+ (NSAttributedString*)heading:(NSString*)text size:(CGFloat)size color:(UIColor*)color {
    return [[NSAttributedString alloc] initWithString:text attributes:@{NSFontAttributeName : [self display:size], NSForegroundColorAttributeName : color}];
}
+ (UIFont*)mono:(CGFloat)size { return [UIFont monospacedSystemFontOfSize:size weight:UIFontWeightRegular]; }

+ (NSString*)formatBytes:(uint64_t)bytes {
    const double gib = bytes / double(1ull << 30);
    if (gib >= 1.0) return [NSString stringWithFormat:@"%.1f GiB", gib];
    return [NSString stringWithFormat:@"%.1f MiB", bytes / double(1ull << 20)];
}
@end
