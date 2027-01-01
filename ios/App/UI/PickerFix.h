#pragma once

// The Open button of iOS's file window does nothing in an app whose bundle identifier is not the one in its signature, which is how many
// signing tools leave it: the window asks for the picked files in the name of the bundle, and iOS refuses without a word. Two cures are
// known: to tell the window the name in the signature (LiveContainer, TweakLoader/DocumentPicker.m; Madeira does the same for folders), and
// to ask for a copy instead of the file where it lies, which needs no such right (LiveContainer's and Nugget's "file picker fix"). Which of
// them works depends on the signature, so there are several ways, and the person goes on to the next one when Open does not answer.

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, VIaPicking) { VIaPickingFolder, VIaPickingFiles };

// A new file window, the way that is set for this kind. Main thread.
UIDocumentPickerViewController* VIaFilePicker(VIaPicking what, NSArray<UTType*>* types);
// The next time this kind is opened another way. Remembered.
void VIaNextPickerWay(VIaPicking what);
// Whether the window has ever handed over something of this kind.
BOOL VIaPickerAnswered(VIaPicking what);
void VIaPickerDidAnswer(VIaPicking what);

NS_ASSUME_NONNULL_END
