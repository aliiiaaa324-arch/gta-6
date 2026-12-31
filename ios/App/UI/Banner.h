#pragma once

#import <UIKit/UIKit.h>

// A pill with the text near the bottom of the window, gone after a few seconds. It takes no touches.
void VIaBanner(NSString* text, UIWindow* window, NSTimeInterval seconds = 2.5);
