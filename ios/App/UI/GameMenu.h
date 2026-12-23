#pragma once

// The menu over the game: the settings a running game takes at once, the on-screen controls, and in the developer build the programming
// menu and the code. The game goes on behind it.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaGameMenu : UIViewController
@property(nonatomic) BOOL gameRuns;  // it cannot be left then: the engine has no way to stop a title
@property(nonatomic, copy, nullable) void (^controlsChanged)(void);
@property(nonatomic, copy, nullable) void (^leave)(void);
@end

NS_ASSUME_NONNULL_END
