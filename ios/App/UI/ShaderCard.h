#pragma once

// How many of the game's shaders are ready while the app makes them (Shaders.h), with a button that stops that and lets it go on.

#import "Components.h"

NS_ASSUME_NONNULL_BEGIN

@interface VIaShaderCard : VIaCardView
+ (BOOL)needed;  // there are some to make
- (instancetype)init;
@end

NS_ASSUME_NONNULL_END
