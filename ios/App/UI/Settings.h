#pragma once

// App settings, stored in NSUserDefaults. The game surface reads the render scale and frame rate; EngineBridge hands
// the values to the engine as PORTBETA_* environment variables when it launches.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaHudMode) { VIaHudOff = 0, VIaHudFPS = 1, VIaHudFull = 2 };

@interface VIaSettings : NSObject
+ (instancetype)shared;

@property(nonatomic) NSInteger targetFPS;       // 30, 60 or 0: no limit (the default)
@property(nonatomic, readonly) NSString* targetFPSText;
@property(nonatomic) double renderScale;        // 0.5 ... 1.0 of the screen's native resolution
@property(nonatomic) VIaHudMode hudMode;
@property(nonatomic) BOOL keepAwake;

@property(nonatomic) BOOL touchControlsEnabled;
@property(nonatomic) BOOL haptics;
@property(nonatomic) double controlOpacity;     // 0.2 ... 1.0
@property(nonatomic) double controlScale;       // 0.7 ... 1.4

// Normalised centre ({0..1, 0..1}) of a touch-control element; nil = the default position.
- (nullable NSValue*)padPositionFor:(NSString*)element;
- (void)setPadPosition:(CGPoint)p for:(NSString*)element;
- (void)resetPadLayout;

// The environment the engine is started with.
- (NSDictionary<NSString*, NSString*>*)engineEnvironment;
@end

NS_ASSUME_NONNULL_END
