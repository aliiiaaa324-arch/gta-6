#import "PadHub.h"

#import <CoreHaptics/CoreHaptics.h>

#include <cstring>

#include "PadProfile.h"
#import "../../../shims_gdk/src/gameinput_gc_read.h"

NSNotificationName const VIaPadHubDidChange = @"VIaPadHubDidChange";

namespace gi = rt::gameinput_mac;

// ---- VIaPad ----------------------------------------------------------------------------------------------------------

@interface VIaPad ()
- (instancetype)initWithController:(GCController*)c;
- (instancetype)initSimulatedDualSense;
- (void)refresh;
@end

@implementation VIaPad {
    GCController* _controller;
    NSString* _name;
    NSString* _category;
    NSInteger _family;
    BOOL _simulated;
    float _batteryLevel;
    NSInteger _batteryState;
    NSInteger _playerIndex;
    BOOL _hasLight, _hasHaptics, _hasMotion, _hasTouchpad, _hasAdaptiveTriggers;
    NSArray<NSString*>* _hapticLocalities;
}

- (instancetype)initWithController:(GCController*)c {
    if ((self = [super init])) {
        _controller = c;
        _name = c.vendorName ?: @"Controller";
        _category = c.productCategory ?: @"";
        _family = static_cast<NSInteger>(via::app::classify_pad(_name.UTF8String, _category.UTF8String));
        [self refresh];
    }
    return self;
}

- (instancetype)initSimulatedDualSense {
    if ((self = [super init])) {
        _simulated = YES;
        _name = @"DualSense Wireless Controller";
        _category = @"DualSense";
        _family = static_cast<NSInteger>(via::app::PadFamily::DualSense);
        _batteryLevel = 0.82f;
        _batteryState = 1;
        _playerIndex = 1;
        _hasLight = _hasHaptics = _hasMotion = _hasTouchpad = _hasAdaptiveTriggers = YES;
        _hapticLocalities = @[ GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle, GCHapticsLocalityLeftTrigger,
                               GCHapticsLocalityRightTrigger ];
    }
    return self;
}

- (void)refreshBattery {
    if (_simulated) return;
    GCController* c = _controller;
    GCDeviceBattery* b = c.battery;
    _batteryLevel = b ? b.batteryLevel : -1.0f;
    switch (b ? b.batteryState : GCDeviceBatteryStateUnknown) {
        case GCDeviceBatteryStateDischarging: _batteryState = 1; break;
        case GCDeviceBatteryStateFull: _batteryState = 2; break;
        case GCDeviceBatteryStateCharging: _batteryState = 3; break;
        default: _batteryState = -1; break;
    }
    _playerIndex = c.playerIndex == GCControllerPlayerIndexUnset ? 0 : static_cast<NSInteger>(c.playerIndex) + 1;
}

- (void)refresh {
    if (_simulated) return;
    GCController* c = _controller;
    [self refreshBattery];
    GCExtendedGamepad* gp = c.extendedGamepad;
    _hasLight = c.light != nil;
    _hasHaptics = c.haptics != nil;
    _hasMotion = c.motion != nil;
    _hasTouchpad = [gp isKindOfClass:GCDualSenseGamepad.class] || [gp isKindOfClass:GCDualShockGamepad.class];
    _hasAdaptiveTriggers = [gp isKindOfClass:GCDualSenseGamepad.class];
    NSMutableArray<NSString*>* l = [NSMutableArray new];
    for (GCHapticsLocality loc in c.haptics.supportedLocalities) [l addObject:loc];
    [l sortUsingSelector:@selector(compare:)];
    _hapticLocalities = l;
}

- (NSString*)familyName { return @(via::app::family_name(static_cast<via::app::PadFamily>(_family))); }
- (NSString*)batteryText { return @(via::app::battery_text(_batteryLevel, static_cast<int>(_batteryState)).c_str()); }
@end

// ---- VIaPadHub -------------------------------------------------------------------------------------------------------

@implementation VIaPadHub {
    NSMutableArray<VIaPad*>* _pads;
    NSMutableDictionary<NSString*, CHHapticEngine*>* _engines;
    dispatch_queue_t _queue;
    BOOL _started;
    BOOL _testing;
    NSArray<NSString*>* _systemReport;
    VIaPad* _simulated;
}

+ (instancetype)shared {
    static VIaPadHub* hub;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ hub = [VIaPadHub new]; });
    return hub;
}

- (instancetype)init {
    if ((self = [super init])) {
        _pads = [NSMutableArray new];
        _engines = [NSMutableDictionary new];
        _systemReport = @[];
        _queue = dispatch_queue_create("portbeta.pad.haptics", DISPATCH_QUEUE_SERIAL);
    }
    return self;
}

- (void)start {
    if (_started) return;
    _started = YES;
    NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
    __weak VIaPadHub* weak = self;
    void (^reload)(NSNotification*) = ^(NSNotification*) { [weak reload]; };
    [nc addObserverForName:GCControllerDidConnectNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:reload];
    [nc addObserverForName:GCControllerDidDisconnectNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:reload];
#if TARGET_OS_SIMULATOR
    // Screenshot runs only: the Simulator cannot attach a controller. The pad is labelled SIMULATED everywhere it shows.
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"via-demo-pad"]) _simulated = [[VIaPad alloc] initSimulatedDualSense];
#endif
    [self reload];
}

- (void)reload {
    NSMutableArray<VIaPad*>* next = [NSMutableArray new];
    for (GCController* c in GCController.controllers) {
        if (!c.extendedGamepad) continue;  // the Siri Remote and other micro/directional profiles are not gamepads
        VIaPad* known = nil;
        for (VIaPad* p in _pads)
            if (p.controller == c) known = p;
        if (!known) known = [[VIaPad alloc] initWithController:c];
        [known refresh];
        [next addObject:known];
    }
    // Demo run: only the simulated DualSense. (The Simulator has a built-in virtual "Gamepad" of its own; it would be listed first
    // and the screenshot would show the Xbox layout.)
    if (_simulated) {
        [next removeAllObjects];
        [next addObject:_simulated];
    }
    // Engines of controllers that went away.
    NSMutableSet<NSString*>* alive = [NSMutableSet new];
    for (VIaPad* p in next)
        if (p.controller) [alive addObject:[NSString stringWithFormat:@"%p|", p.controller]];
    dispatch_async(_queue, ^{
        for (NSString* key in [self->_engines.allKeys copy]) {
            BOOL keep = NO;
            for (NSString* prefix in alive) keep |= [key hasPrefix:prefix];
            if (!keep) [self->_engines removeObjectForKey:key];
        }
    });
    _pads = next;
    if (_testing) [self applyTesting:YES];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaPadHubDidChange object:self];
}

- (NSArray<VIaPad*>*)pads { return [_pads copy]; }
- (VIaPad*)primary { return _pads.firstObject; }
- (NSArray<NSString*>*)systemButtonReport { return _systemReport; }

// ---- reading ----------------------------------------------------------------------------------------------------------

- (VIaPadSample)sampleForPad:(VIaPad*)pad {
    VIaPadSample s;
    std::memset(&s, 0, sizeof s);
    if (pad.simulated) {
        // A fixed pose so a screenshot shows every element drawn: Cross + R1 + D-pad right held, R2 at 71 %.
        s.lx = 0.45f, s.ly = 0.70f, s.rx = -0.30f, s.ry = 0.15f, s.rt = 0.71f;
        s.buttons = gi::btn::A | gi::btn::RightShoulder | gi::btn::Right;
        s.finger[0] = {YES, 0.35f, -0.25f};
        s.hasMotion = YES;
        s.gyro[0] = 0.02f, s.gyro[1] = -0.05f, s.gyro[2] = 0.01f;
        s.gravity[0] = 0.01f, s.gravity[1] = -0.98f, s.gravity[2] = 0.12f;
        return s;
    }
    GCController* c = pad.controller;
    GCExtendedGamepad* gp = c.extendedGamepad;
    if (!gp) return s;
    gi::PadState state;
    bool guide = false;
    gi::read_extended_gamepad(gp, &state, &guide);
    s.lx = state.lx, s.ly = state.ly, s.rx = state.rx, s.ry = state.ry, s.lt = state.lt, s.rt = state.rt;
    s.buttons = state.buttons;
    s.guide = guide;
    GCControllerButtonInput* click = nil;
    GCControllerDirectionPad *p1 = nil, *p2 = nil;
    if ([gp isKindOfClass:GCDualSenseGamepad.class]) {
        GCDualSenseGamepad* ds = (GCDualSenseGamepad*)gp;
        click = ds.touchpadButton, p1 = ds.touchpadPrimary, p2 = ds.touchpadSecondary;
    } else if ([gp isKindOfClass:GCDualShockGamepad.class]) {
        GCDualShockGamepad* d4 = (GCDualShockGamepad*)gp;
        click = d4.touchpadButton, p1 = d4.touchpadPrimary, p2 = d4.touchpadSecondary;
    }
    s.touchpadClick = click.pressed;
    GCControllerDirectionPad* pads[2] = {p1, p2};
    for (int i = 0; i < 2; ++i) {
        const float x = pads[i].xAxis.value, y = pads[i].yAxis.value;
        s.finger[i] = {x != 0.0f || y != 0.0f, x, y};  // a finger exactly on the centre reads as no finger
    }
    GCMotion* m = c.motion;
    if (m && m.sensorsActive) {
        s.hasMotion = YES;
        s.gyro[0] = static_cast<float>(m.rotationRate.x), s.gyro[1] = static_cast<float>(m.rotationRate.y),
        s.gyro[2] = static_cast<float>(m.rotationRate.z);
        s.gravity[0] = static_cast<float>(m.gravity.x), s.gravity[1] = static_cast<float>(m.gravity.y),
        s.gravity[2] = static_cast<float>(m.gravity.z);
    }
    return s;
}

// ---- the Controls page is on screen -----------------------------------------------------------------------------------

- (void)setTesting:(BOOL)on {
    _testing = on;
    [self applyTesting:on];
}

- (void)applyTesting:(BOOL)on {
    NSMutableArray<NSString*>* report = [NSMutableArray new];
    for (VIaPad* p in _pads) {
        GCController* c = p.controller;
        if (!c) continue;
        GCMotion* m = c.motion;
        if (m && m.sensorsRequireManualActivation) m.sensorsActive = on;
        if (!on) {
            gi::return_system_buttons_to_system(c);
            continue;
        }
        for (const gi::SystemButton& b : gi::hand_system_buttons_to_app(c)) {
            if (!b.present) continue;
            [report addObject:[NSString stringWithFormat:@"%@ button: %@%@", [NSString stringWithUTF8String:b.name] ?: @"",
                               b.handed_to_app ? @"handed to GTA VI Port" : @"left to iOS",
                               b.bound_to_system ? @" (iOS binds it to screenshots / recording)" : @" (no system gesture bound)"]];
        }
    }
    if (on) _systemReport = report;
}

// ---- DualSense actions ------------------------------------------------------------------------------------------------

- (void)setLightColor:(UIColor*)color forPad:(VIaPad*)pad {
    GCDeviceLight* light = pad.controller.light;
    if (!light) return;
    CGFloat r = 0, g = 0, b = 0, a = 0;
    [color getRed:&r green:&g blue:&b alpha:&a];
    light.color = [[GCColor alloc] initWithRed:static_cast<float>(r) green:static_cast<float>(g) blue:static_cast<float>(b)];
}

- (void)playHapticsAt:(NSString*)locality forPad:(VIaPad*)pad completion:(void (^)(NSString*))done {
    GCController* c = pad.controller;
    if (!c) {
        done(@"simulated pad: nothing to vibrate");
        return;
    }
    NSString* key = [NSString stringWithFormat:@"%p|%@", c, locality];
    dispatch_async(_queue, ^{
        NSString* result = nil;
        CHHapticEngine* engine = self->_engines[key];
        if (!engine) {
            engine = [c.haptics createEngineWithLocality:locality];
            if (engine) {
                engine.autoShutdownEnabled = YES;
                self->_engines[key] = engine;
            }
        }
        NSError* error = nil;
        if (!engine) {
            result = [NSString stringWithFormat:@"%@: the controller has no motor there", locality];
        } else if (![engine startAndReturnError:&error]) {
            result = [NSString stringWithFormat:@"%@: the haptic engine did not start (%@)", locality, error.localizedDescription];
        } else {
            CHHapticEventParameter* intensity = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1.0f];
            CHHapticEventParameter* sharpness = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.5f];
            CHHapticEvent* event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
                                                                  parameters:@[ intensity, sharpness ]
                                                                relativeTime:0
                                                                    duration:0.7];
            CHHapticPattern* pattern = [[CHHapticPattern alloc] initWithEvents:@[ event ] parameters:@[] error:&error];
            id<CHHapticPatternPlayer> player = pattern ? [engine createPlayerWithPattern:pattern error:&error] : nil;
            if (!player || ![player startAtTime:CHHapticTimeImmediate error:&error])
                result = [NSString stringWithFormat:@"%@: could not play (%@)", locality, error.localizedDescription];
            else
                result = [NSString stringWithFormat:@"%@: played for 0.7 s", locality];
        }
        dispatch_async(dispatch_get_main_queue(), ^{ done(result); });
    });
}

- (NSString*)setTriggerMode:(NSInteger)mode forPad:(VIaPad*)pad {
    if (pad.simulated) return @"simulated pad: nothing to change";
    GCExtendedGamepad* gp = pad.controller.extendedGamepad;
    if (![gp isKindOfClass:GCDualSenseGamepad.class]) return @"this controller has no adaptive triggers";
    GCDualSenseGamepad* ds = (GCDualSenseGamepad*)gp;
    for (GCDualSenseAdaptiveTrigger* t in @[ ds.leftTrigger, ds.rightTrigger ]) {
        switch (mode) {
            case 1: [t setModeFeedbackWithStartPosition:0.15f resistiveStrength:0.8f]; break;
            case 2: [t setModeWeaponWithStartPosition:0.25f endPosition:0.6f resistiveStrength:0.9f]; break;
            case 3: [t setModeVibrationWithStartPosition:0.1f amplitude:0.8f frequency:0.5f]; break;
            default: [t setModeOff]; break;
        }
    }
    static NSString* const names[] = {@"off", @"resistance", @"weapon click", @"vibration"};
    return [NSString stringWithFormat:@"both triggers: %@", names[mode >= 0 && mode <= 3 ? mode : 0]];
}

static NSString* StatusText(GCDualSenseAdaptiveTriggerStatus s) {
    switch (s) {
        case GCDualSenseAdaptiveTriggerStatusFeedbackNoLoad: return @"resistance armed";
        case GCDualSenseAdaptiveTriggerStatusFeedbackLoadApplied: return @"resistance applied";
        case GCDualSenseAdaptiveTriggerStatusWeaponReady: return @"weapon ready";
        case GCDualSenseAdaptiveTriggerStatusWeaponFiring: return @"weapon firing";
        case GCDualSenseAdaptiveTriggerStatusWeaponFired: return @"weapon fired";
        case GCDualSenseAdaptiveTriggerStatusVibrationNotVibrating: return @"vibration armed";
        case GCDualSenseAdaptiveTriggerStatusVibrationIsVibrating: return @"vibrating";
        case GCDualSenseAdaptiveTriggerStatusSlopeFeedbackReady: return @"slope ready";
        case GCDualSenseAdaptiveTriggerStatusSlopeFeedbackApplyingLoad: return @"slope applying load";
        case GCDualSenseAdaptiveTriggerStatusSlopeFeedbackFinished: return @"slope finished";
        default: return @"off";
    }
}

- (NSString*)triggerStatusForPad:(VIaPad*)pad {
    if (pad.simulated) return @"L2 off  ·  R2 off";
    GCExtendedGamepad* gp = pad.controller.extendedGamepad;
    if (![gp isKindOfClass:GCDualSenseGamepad.class]) return @"";
    GCDualSenseGamepad* ds = (GCDualSenseGamepad*)gp;
    return [NSString stringWithFormat:@"L2 %@  ·  R2 %@", StatusText(ds.leftTrigger.status), StatusText(ds.rightTrigger.status)];
}
@end
