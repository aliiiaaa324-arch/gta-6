#pragma once

// The on-screen gamepad: two sticks, four face buttons, bumpers/triggers, Start/Back. Multi-touch; in edit mode the
// elements can be dragged and the positions are stored in VIaSettings. The engine reads `state` (an Xbox-style pad).

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

enum : uint32_t {
    VIaPadA = 1u << 0, VIaPadB = 1u << 1, VIaPadX = 1u << 2, VIaPadY = 1u << 3,
    VIaPadLB = 1u << 4, VIaPadRB = 1u << 5, VIaPadStart = 1u << 6, VIaPadBack = 1u << 7,
    VIaPadL3 = 1u << 8, VIaPadR3 = 1u << 9,
};

typedef struct {
    float lx, ly;  // left stick, -1 ... 1, up positive
    float rx, ry;  // right stick
    float lt, rt;  // triggers 0 ... 1
    uint32_t buttons;
} VIaPadState;

@interface VIaTouchControlsView : UIView
@property(nonatomic) BOOL editing;
@property(nonatomic, readonly) VIaPadState state;
@property(nonatomic, copy, nullable) void (^onChange)(VIaPadState state);
- (void)reloadFromSettings;  // positions, size and opacity
- (void)resetLayout;
@end

NS_ASSUME_NONNULL_END
