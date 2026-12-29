#pragma once

// Everything that can be chosen, in sections beside each other: the settings of the engine and of the game's graphics (Options.h), the
// profiles of saved games, the on-screen buttons, the game's files, and what takes up storage. Over them the three presets.

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaSettingsViewController : VIaPageViewController
@end

// Shown, a button or hidden: the console over every page and the Code page (Console.h). `hint`: with what each of them means.
// Developer build only.
UIView* VIaProgrammingMenuChoice(BOOL hint);

NS_ASSUME_NONNULL_END
