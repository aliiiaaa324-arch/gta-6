#pragma once

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Controls page: a live, touchable preview of the on-screen gamepad plus its settings and layout editor.
@interface VIaControlsViewController : VIaPageViewController
- (void)setEditingLayout:(BOOL)on;
@end

NS_ASSUME_NONNULL_END
