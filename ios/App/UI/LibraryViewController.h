#pragma once

#import <UIKit/UIKit.h>

#import "PageViewController.h"

NS_ASSUME_NONNULL_BEGIN

// The Library tab: pick the game folder, see what the checks found, start the title.
@interface VIaLibraryViewController : VIaPageViewController <UIDocumentPickerDelegate>
// Test hook for the simulator screenshot run: adopt a folder without the Files picker.
- (void)adoptFolderAtPath:(NSString*)path;
// Test hook for the simulator screenshot run: the whole archive import on files of the simulator's disk (no Files picker), without the
// confirmation question. The unpacking, the progress sheet and the game card are the real ones.
- (void)importArchiveAtPaths:(NSArray<NSString*>*)paths autoConfirm:(BOOL)autoConfirm;
- (void)presentGameScreen;
// What this page knows about the game, for the developer checks (DevTestCases.h): present, ready, incomplete (BOOL), package,
// executable, shaders (missing when there are none), shaderHashes (BOOL), shaderIndexBytes (NSNumber), problems (NSArray<NSString*>).
// Main queue only.
- (NSDictionary<NSString*, id>*)gameFacts;
@end

NS_ASSUME_NONNULL_END
