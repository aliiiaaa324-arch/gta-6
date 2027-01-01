#pragma once

// The Open button of iOS's file window does nothing in an app whose bundle identifier is not the one in its signature, which is how many
// signing tools leave it: the window asks for the picked files in the name of the bundle, and iOS refuses without a word. This tells the
// window the name in the signature. The cause and the place are known from LiveContainer (TweakLoader/DocumentPicker.m), which does the same
// for the apps in it. No phone has run this yet.

#import <Foundation/Foundation.h>

// Before a picker is made. Does nothing when both names are the same. Main thread.
void VIaFixFilePicker(void);
