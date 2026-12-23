#import "Settings.h"

#import "DeviceFacts.h"
#import "EngineBridge.h"

NSNotificationName const VIaSettingsDidChange = @"VIaSettingsDidChange";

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
        [_d registerDefaults:@{kTouch : @YES, kHaptics : @YES, kOpacity : @0.75, kPadScale : @1.0}];
    }
    return self;
}

static NSString* DefaultsKey(const std::string& key) { return [@"via." stringByAppendingString:via::app::ns_of(key)]; }

- (std::string)valueOf:(const std::string&)key {
    const via::app::Option& o = via::app::option(key);
    NSString* value = [_d stringForKey:DefaultsKey(key)];
    return value ? via::app::checked_value(o, via::app::std_of(value)) : o.usual;
}

- (void)set:(const std::string&)value of:(const std::string&)key {
    const via::app::Option& o = via::app::option(key);
    [_d setObject:via::app::ns_of(via::app::checked_value(o, value)) forKey:DefaultsKey(key)];
    if (o.live) [VIaEngineBridge setting:key changedTo:[self valueOf:key]];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaSettingsDidChange object:nil];
}

- (void)setUsual {
    for (const via::app::Option& o : via::app::options()) [_d removeObjectForKey:DefaultsKey(o.key)];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaSettingsDidChange object:nil];
}

- (std::vector<std::pair<std::string, std::string>>)engineEnvironment {
    return via::app::engine_environment([self](const std::string& key) { return [self valueOf:key]; });
}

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

@end
