#import "Settings.h"

#import "DeviceFacts.h"
#import "EngineBridge.h"
#import "LogBuffer.h"

#include <unistd.h>

NSNotificationName const VIaSettingsDidChange = @"VIaSettingsDidChange";

static NSString* const kTouch = @"via.touchControls";
static NSString* const kHaptics = @"via.haptics";
static NSString* const kOpacity = @"via.controlOpacity";
static NSString* const kPadScale = @"via.controlScale";
static NSString* const kCamera = @"via.cameraSpeed";
static NSString* const kAim = @"via.aimStays";
static NSString* const kPlaces = @"via.padPlaces";
static NSString* const kSteps = @"via.stepsAfterBadEnd";    // {of: the build, steps: Recovery.h's text}
static NSString* const kLearned = @"via.learnedFromRun";    // when that run began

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
        [_d registerDefaults:@{kTouch : @YES, kHaptics : @YES, kOpacity : @0.8, kPadScale : @1.0, kCamera : @1.0, kAim : @YES}];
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
    return via::app::engine_environment([self](const std::string& key) { return [self usedValueOf:key]; });
}

- (std::string)usedValueOf:(const std::string&)key {
    for (const auto& [name, value] : [self changesAfterBadEnd])
        if (name == key) return value;
    return [self valueOf:key];
}

// Another build may have mended the cause: it begins with the person's own.
static NSString* Build() { return [NSBundle.mainBundle objectForInfoDictionaryKey:@"VIACommit"] ?: @""; }

- (via::app::Steps)steps {
    NSDictionary* kept = [_d dictionaryForKey:kSteps];
    NSString* steps = [kept[@"of"] isEqual:Build()] ? kept[@"steps"] : nil;
    return [steps isKindOfClass:NSString.class] ? via::app::steps_of(via::app::std_of(steps)) : via::app::Steps{};
}

- (via::app::ValueOf)ownInForce {
    return [self](const std::string& key) { return via::app::in_force(key, [self](const std::string& k) { return [self valueOf:k]; }); };
}

- (via::app::Changes)changesAfterBadEnd {
    return [self valueOf:"recover"] == "on" ? via::app::changes_of([self steps], [self ownInForce]) : via::app::Changes{};
}

- (void)learnFromLastRun {
    const char* folder = [VIaEngineBridge runLogDirectory].fileSystemRepresentation;
    const via::app::RunLogState run = via::app::run_log_state(folder, static_cast<uint32_t>(getpid()), 0);
    if (!via::app::ended_badly(run) || run.frame_test || run.started.empty() || [via::app::ns_of(run.started) isEqual:[_d stringForKey:kLearned]]) return;
    [_d setObject:via::app::ns_of(run.started) forKey:kLearned];
    const std::string before = text_of([self steps]), now = text_of(via::app::after([self steps], via::app::run_end(via::app::run_log_read_tail(folder, 1 << 20)).cause, [self ownInForce]));
    if (now == before) return;
    [_d setObject:@{@"of" : Build(), @"steps" : via::app::ns_of(now)} forKey:kSteps];
    if (const via::app::Changes changes = [self changesAfterBadEnd]; !changes.empty())
        [VIaLog add:@"The last game ended badly. The next one starts with: %@", via::app::ns_of(via::app::words_of(changes))];
    [self changed:NO];
}

- (void)forgetBadEnds {
    [_d removeObjectForKey:kSteps];
    [self changed:YES];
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
