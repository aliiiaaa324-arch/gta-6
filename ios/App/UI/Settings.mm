#import "Settings.h"

static NSString* const kFPS = @"via.fps";
static NSString* const kScale = @"via.renderScale";
static NSString* const kHud = @"via.hud";
static NSString* const kAwake = @"via.keepAwake";
static NSString* const kTouch = @"via.touchControls";
static NSString* const kHaptics = @"via.haptics";
static NSString* const kOpacity = @"via.controlOpacity";
static NSString* const kPadScale = @"via.controlScale";
static NSString* const kLayout = @"via.padLayout";

@implementation VIaSettings {
    NSUserDefaults* _d;
}
+ (instancetype)shared {
    static VIaSettings* s;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ s = [VIaSettings new]; });
    return s;
}
- (instancetype)init {
    if ((self = [super init])) {
        _d = NSUserDefaults.standardUserDefaults;
        [_d registerDefaults:@{
            kFPS : @0, kScale : @1.0, kHud : @(VIaHudFPS), kAwake : @YES, kTouch : @YES, kHaptics : @YES,
            kOpacity : @0.75, kPadScale : @1.0,
        }];
    }
    return self;
}
- (NSInteger)targetFPS { return [_d integerForKey:kFPS]; }
- (void)setTargetFPS:(NSInteger)v { [_d setInteger:(v <= 0 ? 0 : v >= 60 ? 60 : 30) forKey:kFPS]; }
- (NSString*)targetFPSText { return self.targetFPS ? [NSString stringWithFormat:@"%ld fps at most", (long)self.targetFPS] : @"no limit"; }
- (double)renderScale { return [_d doubleForKey:kScale]; }
- (void)setRenderScale:(double)v { [_d setDouble:MAX(0.5, MIN(1.0, v)) forKey:kScale]; }
- (VIaHudMode)hudMode { return (VIaHudMode)[_d integerForKey:kHud]; }
- (void)setHudMode:(VIaHudMode)v { [_d setInteger:v forKey:kHud]; }
- (BOOL)keepAwake { return [_d boolForKey:kAwake]; }
- (void)setKeepAwake:(BOOL)v { [_d setBool:v forKey:kAwake]; }
- (BOOL)touchControlsEnabled { return [_d boolForKey:kTouch]; }
- (void)setTouchControlsEnabled:(BOOL)v { [_d setBool:v forKey:kTouch]; }
- (BOOL)haptics { return [_d boolForKey:kHaptics]; }
- (void)setHaptics:(BOOL)v { [_d setBool:v forKey:kHaptics]; }
- (double)controlOpacity { return [_d doubleForKey:kOpacity]; }
- (void)setControlOpacity:(double)v { [_d setDouble:MAX(0.2, MIN(1.0, v)) forKey:kOpacity]; }
- (double)controlScale { return [_d doubleForKey:kPadScale]; }
- (void)setControlScale:(double)v { [_d setDouble:MAX(0.7, MIN(1.4, v)) forKey:kPadScale]; }

- (NSValue*)padPositionFor:(NSString*)element {
    NSArray* a = [_d dictionaryForKey:kLayout][element];
    if (a.count != 2) return nil;
    return [NSValue valueWithCGPoint:CGPointMake([a[0] doubleValue], [a[1] doubleValue])];
}
- (void)setPadPosition:(CGPoint)p for:(NSString*)element {
    NSMutableDictionary* m = [[_d dictionaryForKey:kLayout] mutableCopy] ?: [NSMutableDictionary new];
    m[element] = @[ @(p.x), @(p.y) ];
    [_d setObject:m forKey:kLayout];
}
- (void)resetPadLayout { [_d removeObjectForKey:kLayout]; }

- (NSDictionary<NSString*, NSString*>*)engineEnvironment {
    // Without a limit the title's waits return at once (xbox_present.cpp); 120 is the display's own rate.
    return @{
        @"LEONIDA_PRESENT_UNCAP" : self.targetFPS ? @"0" : @"1",
        @"PORTBETA_TARGET_FPS" : [NSString stringWithFormat:@"%ld", (long)(self.targetFPS ?: 120)],
        @"PORTBETA_RENDER_SCALE" : [NSString stringWithFormat:@"%.2f", self.renderScale],
        @"PORTBETA_HUD" : @[ @"off", @"fps", @"full" ][self.hudMode],
    };
}
@end
