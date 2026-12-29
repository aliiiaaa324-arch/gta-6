#pragma once

// The on-screen buttons over the game (PadLayout.h): a stick, a button for each thing the person does, and the camera, which a drag on the
// free part of the screen turns. While `editing` they are moved instead, and a tap chooses one. The engine reads `state` (an Xbox-style pad).

#import <UIKit/UIKit.h>

#include "PadLayout.h"
#include "PadProfile.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaTouchControlsView : UIView
@property(nonatomic) BOOL editing;
@property(nonatomic) BOOL driving;
@property(nonatomic, readonly) via::app::TouchState state;
@property(nonatomic, copy, nullable) void (^onChange)(const via::app::TouchState& state);
@property(nonatomic, copy, nullable) void (^openMenu)(void);
@property(nonatomic, copy, nullable) void (^chose)(NSString* _Nullable button);  // while editing
@property(nonatomic, copy, nullable) void (^dragging)(BOOL on);                  // the same
@property(nonatomic, copy, nullable) NSString* chosen;
- (void)reloadFromSettings;  // places, sizes, opacity
@end

UIImage* _Nullable VIaPadSymbol(const std::string& symbol, CGFloat size);  // white; nil: this iOS has none of that name

NS_ASSUME_NONNULL_END
