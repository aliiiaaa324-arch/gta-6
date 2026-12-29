#import "Settings.h"

#import "DeviceFacts.h"
#import "EngineBridge.h"

NSNotificationName const VIaSettingsDidChange = @"VIaSettingsDidChange";

static NSString* const kTouch = @"via.touchControls";
static NSString* const kHaptics = @"via.haptics";
static NSString* const kOpacity = @"via.controlOpacity";
static NSString* const kPadScale = @"via.controlScale";
static NSString* const kCamera = @"via.cameraSpeed";
static NSString* const kAim = @"via.aimStays";
static NSString* const kPlaces = @"via.padPlaces";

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
        [_d registerDefaults:@{kTouch : @YES, kHaptics : @YES, kOpacity : @0.75, kPadScale : @1.0, kCamera : @1.0, kAim : @YES}];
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
    [self changed:o.live];
}

- (void)changed:(BOOL)live {
    if (live) [VIaEngineBridge settingsChanged];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaSettingsDidChange object:nil];
}

- (void)usePreset:(const via::app::Preset&)preset {
    for (const auto& [key, value] : via::app::all_values(preset)) [_d setObject:via::app::ns_of(value) forKey:DefaultsKey(key)];
    [_d setObject:@"off" forKey:DefaultsKey("boost")];
    [self changed:YES];
}

- (void)setUsual {
    for (const via::app::Option& o : via::app::options()) [_d removeObjectForKey:DefaultsKey(o.key)];
    [self changed:YES];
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

- (double)cameraSpeed { return [_d doubleForKey:kCamera]; }
- (void)setCameraSpeed:(double)v { [_d setDouble:MAX(0.4, MIN(2.5, v)) forKey:kCamera]; }
- (BOOL)aimStays { return [_d boolForKey:kAim]; }
- (void)setAimStays:(BOOL)v { [_d setBool:v forKey:kAim]; }

- (via::app::PadPlace)placeOf:(const via::app::PadButton&)button {
    NSString* text = [_d dictionaryForKey:kPlaces][via::app::ns_of(button.id)];
    return [text isKindOfClass:NSString.class] ? via::app::place_of(via::app::std_of(text)).value_or(usual_place(button)) : usual_place(button);
}
- (void)setPlace:(const via::app::PadPlace&)place of:(const via::app::PadButton&)button {
    NSMutableDictionary* all = [[_d dictionaryForKey:kPlaces] mutableCopy] ?: [NSMutableDictionary new];
    all[via::app::ns_of(button.id)] = via::app::ns_of(text_of(place));
    [_d setObject:all forKey:kPlaces];
}
- (void)resetPlaces {
    [_d removeObjectForKey:kPlaces];
    [_d removeObjectForKey:kPadScale];
}

@end
