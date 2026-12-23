#pragma once

// The controls of the settings table (Options.h): the same on the Settings page, in the short list of the Play page and in the menu over the
// game. A change is stored at once.

#import <UIKit/UIKit.h>

#include "Options.h"

NS_ASSUME_NONNULL_BEGIN

UIView* VIaOptionRow(const via::app::Option& option, BOOL hint);

NS_ASSUME_NONNULL_END
