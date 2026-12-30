#pragma once

// What the person chose, kept in NSUserDefaults: the settings of the engine (the table in Options.h) and those of the on-screen controls.

#import <UIKit/UIKit.h>

#include "Options.h"
#include "PadLayout.h"
#include "Recovery.h"

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaSettingsDidChange;  // one of the table

@interface VIaSettings : NSObject
+ (instancetype)shared;

- (std::string)valueOf:(const std::string&)key;
- (void)set:(const std::string&)value of:(const std::string&)key;  // a running game takes it at once when the option is a live one
- (void)usePreset:(const via::app::Preset&)preset;                 // and the boost off
- (void)setUsual;                                                  // every one of the table
- (std::string)usedValueOf:(const std::string&)key;                 // with the changes below over it
- (std::vector<std::pair<std::string, std::string>>)engineEnvironment;

// What lies over the person's own settings since a run ended badly (Recovery.h); empty when nothing does.
- (via::app::Changes)changesAfterBadEnd;
- (void)learnFromLastRun;   // looks at each run once
- (void)forgetBadEnds;      // the person's own again

@property(nonatomic) BOOL touchControlsEnabled;
@property(nonatomic) BOOL haptics;
@property(nonatomic) double controlOpacity;     // 0.2 ... 1.0
@property(nonatomic) double controlScale;       // 0.7 ... 1.4

@property(nonatomic) double cameraSpeed;        // 0.4 ... 2.5
@property(nonatomic) BOOL aimStays;             // a tap on the aim button aims until the next one

- (via::app::PadPlace)placeOf:(const via::app::PadButton&)button;
- (void)setPlace:(const via::app::PadPlace&)place of:(const via::app::PadButton&)button;
- (void)resetPlaces;  // and the size of all
@end

NS_ASSUME_NONNULL_END
