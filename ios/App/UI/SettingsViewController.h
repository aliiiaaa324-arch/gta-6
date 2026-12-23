#pragma once

// The settings of the engine (Options.h): all of them in their groups, or as a sheet over the Play page only those people change most.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaSettingsViewController : VIaPageViewController
@property(nonatomic) BOOL quick;
@end

// Shown, a button or hidden: the console over every page and the Code page (Console.h). Developer build only.
UIView* VIaProgrammingMenuChoice(void);

NS_ASSUME_NONNULL_END
