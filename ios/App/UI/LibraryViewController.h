#pragma once

#import <UIKit/UIKit.h>

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Library tab: pick the game folder, see what the checks found, start the title.
@interface VIaLibraryViewController : VIaPageViewController <UIDocumentPickerDelegate>
// Test hook for the simulator screenshot run: adopt a folder without the Files picker.
- (void)adoptFolderAtPath:(NSString*)path;
- (void)presentGameScreen;
@end

NS_ASSUME_NONNULL_END
