// What GameInput's GameController backend and GTA VI Port's Controls tab share, so the live test on screen shows exactly
// what the title is given: GCExtendedGamepad -> PadState, and asking iOS to hand the menu buttons to the app.
// Objective-C++ only (include from .mm files); system frameworks only.
#pragma once

#import <Foundation/Foundation.h>
#import <GameController/GameController.h>

#include <vector>

#include "gameinput_pad.h"

namespace rt::gameinput_mac {

// The elements GameInput's gamepad has, read from a controller's extended profile. `guide` is the home/PS/Xbox button,
// which GameInput has no bit for (the backend reports it separately).
inline void read_extended_gamepad(GCExtendedGamepad* gp, PadState* state, bool* guide) {
    PadElements e;
    e.a = gp.buttonA.pressed;
    e.b = gp.buttonB.pressed;
    e.x = gp.buttonX.pressed;
    e.y = gp.buttonY.pressed;
    e.left_shoulder = gp.leftShoulder.pressed;
    e.right_shoulder = gp.rightShoulder.pressed;
    e.left_thumb = gp.leftThumbstickButton.pressed;
    e.right_thumb = gp.rightThumbstickButton.pressed;
    e.up = gp.dpad.up.pressed;
    e.down = gp.dpad.down.pressed;
    e.left = gp.dpad.left.pressed;
    e.right = gp.dpad.right.pressed;
    e.menu = gp.buttonMenu.pressed;
    e.options = gp.buttonOptions.pressed;
    e.left_trigger = gp.leftTrigger.value;
    e.right_trigger = gp.rightTrigger.value;
    e.lx = gp.leftThumbstick.xAxis.value;
    e.ly = gp.leftThumbstick.yAxis.value;
    e.rx = gp.rightThumbstick.xAxis.value;
    e.ry = gp.rightThumbstick.yAxis.value;
    *state = pad_state_from_elements(e);
    *guide = gp.buttonHome.pressed;
}

// iOS binds a long press of the Options button (Create on a DualSense, View on an Xbox pad) and of the Share button to
// screenshots and screen recording, and holds back the short press until it knows which it was (GCControllerElement.h).
// The title uses View, so those buttons are handed to the app. `bound_to_system` is what iOS reports before the request,
// `handed_to_app` what the element's preferred state is after it; whether iOS honours it is only known on a device.
struct SystemButton {
    const char* name = "";
    bool present = false;
    bool bound_to_system = false;
    bool handed_to_app = false;
};

inline std::vector<SystemButton> hand_system_buttons_to_app(GCController* controller) {
    std::vector<SystemButton> out;
    auto handle = [&](const char* name, NSString* key) {
        SystemButton b;
        b.name = name;
        GCControllerButtonInput* button = controller.physicalInputProfile.buttons[key];
        if (button) {
            b.present = true;
            b.bound_to_system = button.boundToSystemGesture;
            if (b.bound_to_system) button.preferredSystemGestureState = GCSystemGestureStateDisabled;
            b.handed_to_app = button.preferredSystemGestureState == GCSystemGestureStateDisabled;
        }
        out.push_back(b);
    };
    handle("Options", GCInputButtonOptions);
    handle("Share", GCInputButtonShare);
    return out;
}

// Gives the buttons back to the system (the default). The Controls tab asks only while it is on screen.
inline void return_system_buttons_to_system(GCController* controller) {
    for (NSString* key in @[ GCInputButtonOptions, GCInputButtonShare ]) {
        GCControllerButtonInput* button = controller.physicalInputProfile.buttons[key];
        if (button) button.preferredSystemGestureState = GCSystemGestureStateEnabled;
    }
}

}  // namespace rt::gameinput_mac
