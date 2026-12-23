#pragma once

// The hardware gamepads the Controls page shows and tests: DualSense, DualShock 4, Xbox, MFi. It reads them the way the
// engine's GameInput backend does (the same function, shims_gdk/src/gameinput_gc_read.h), so the live test is what the
// title is given. The title itself reads them through that backend once it runs; nothing here feeds the engine.

#import <GameController/GameController.h>
#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

// Posted on the main queue when a controller connects or disconnects.
extern NSNotificationName const VIaPadHubDidChange;

typedef struct {
    BOOL active;
    float x, y;  // -1 ... 1, up positive
} VIaFinger;

typedef struct {
    float lx, ly, rx, ry, lt, rt;  // what GameInput gets: sticks -1 ... 1 (up positive), triggers 0 ... 1
    uint32_t buttons;              // rt::gameinput_mac::btn bits
    BOOL guide;                    // PS / Xbox button: not sent to the title
    BOOL touchpadClick;            // DualSense / DualShock 4 touchpad press: not sent
    VIaFinger finger[2];           // touchpad contacts: not sent
    BOOL hasMotion;
    float gyro[3];                 // rad/s: not sent
    float gravity[3];              // g: not sent
} VIaPadSample;

@interface VIaPad : NSObject
@property(nonatomic, readonly, nullable) GCController* controller;  // nil for the simulated pad
@property(nonatomic, readonly) NSString* name;
@property(nonatomic, readonly) NSString* category;
@property(nonatomic, readonly) NSInteger family;                     // via::app::PadFamily
@property(nonatomic, readonly) NSString* familyName;
@property(nonatomic, readonly) BOOL simulated;                      // Simulator screenshots only (-via-demo-pad 1)
@property(nonatomic, readonly) float batteryLevel;                  // 0 ... 1, -1 unknown
@property(nonatomic, readonly) NSInteger batteryState;              // 1 discharging, 2 full, 3 charging, -1 unknown
@property(nonatomic, readonly) NSInteger playerIndex;               // 1 ... 4, 0 unset
@property(nonatomic, readonly) BOOL hasLight, hasHaptics, hasMotion, hasTouchpad, hasAdaptiveTriggers;
@property(nonatomic, readonly) NSArray<NSString*>* hapticLocalities;  // what the controller can vibrate
- (NSString*)batteryText;
- (void)refreshBattery;  // battery and player index again (they change while connected)
@end

@interface VIaPadHub : NSObject
+ (instancetype)shared;
- (void)start;  // idempotent
@property(nonatomic, readonly) NSArray<VIaPad*>* pads;
@property(nonatomic, readonly, nullable) VIaPad* primary;

- (VIaPadSample)sampleForPad:(VIaPad*)pad;

// While the Controls page is on screen: gyro and accelerometer on, and the menu buttons handed to the app (what the
// engine backend asks for when the title runs). Off again when it disappears.
- (void)setTesting:(BOOL)on;
@property(nonatomic, readonly) NSArray<NSString*>* systemButtonReport;

// DualSense (and any pad with a light bar / haptics / adaptive triggers). Results are what the controller answered.
- (void)setLightColor:(UIColor*)color forPad:(VIaPad*)pad;
- (void)playHapticsAt:(NSString*)locality forPad:(VIaPad*)pad completion:(void (^)(NSString* result))done;
// mode: 0 off, 1 resistance on the whole travel, 2 weapon (click), 3 vibration. Both triggers. Returns what was asked.
- (NSString*)setTriggerMode:(NSInteger)mode forPad:(VIaPad*)pad;
- (NSString*)triggerStatusForPad:(VIaPad*)pad;  // "L2 resistance applied · R2 off"
@end

NS_ASSUME_NONNULL_END
