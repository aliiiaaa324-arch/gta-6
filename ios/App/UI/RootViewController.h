#pragma once

// The app's pages under one bar, landscape: PLAY and SETTINGS at the left, the name of the app in the middle, SUPPORT and CONTROLS at the
// right, and in the developer build CODE.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSUInteger, VIaPage) { VIaPagePlay, VIaPageSupport, VIaPageSettings, VIaPageControls, VIaPageCode };

@interface VIaRootViewController : UIViewController
@property(nonatomic) VIaPage page;
- (void)openSettings:(NSString*)section;
- (void)openControls:(NSString*)section;
- (void)editButtons;  // the on-screen buttons, on a screen of their own
+ (nullable VIaRootViewController*)over:(UIViewController*)page;  // the one `page` is in
@end

NS_ASSUME_NONNULL_END
