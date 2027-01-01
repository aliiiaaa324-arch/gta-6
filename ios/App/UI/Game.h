#pragma once

// The game this app plays: a folder the person chose in Files, which stays where it is and is only read, or their ZIP or RAR unpacked into
// the app's storage. It is remembered between launches. Main queue only.

#import <UIKit/UIKit.h>

#include "GameFolder.h"
#include "GameParts.h"

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaGameDidChange;  // another game or none, another state of its files, a run that started or ended

@interface VIaGame : NSObject
+ (instancetype)shared;  // the first call opens the game of the last launch
@property(nonatomic, readonly, nullable) NSString* name;  // of its folder; nil: there is none
@property(nonatomic, readonly) BOOL unpacked;             // it is in the app's storage
@property(nonatomic, readonly) uint64_t storedBytes;      // what it takes up there; 0 until it is counted
@property(nonatomic, readonly) BOOL unpackUnfinished;     // the app was closed, or ran out of room, while it unpacked into this game
@property(nonatomic, readonly) BOOL playing;
@property(nonatomic, readonly) BOOL paused;               // it runs, but stands still behind the app's pages (goHome)
- (const via::app::Scan&)scan;
- (const via::app::FileReport&)files;  // of the whole copy, file by file; empty until it was looked through
- (void)checkFilesThen:(dispatch_block_t)done;  // looks through them now
- (void)lookAgain;  // files may have been added in the Files app

// Asks for the game's files over `page`, whatever they are: a folder, ZIP or RAR files, data files, or several of these at once, an archive
// in an archive too. `done` gets YES when something was added.
- (void)addFrom:(UIViewController*)page done:(void (^)(BOOL added))done;
- (void)finishUnpackingFrom:(UIViewController*)page done:(void (^)(BOOL added))done;
// Files that were put into the app's own folder with the Files app: asks over `page` whether to take them in. Says nothing when none are there.
- (void)lookForDroppedFrom:(UIViewController*)page;
// Files another app handed over, as the Files app does with Share, then Leonida. No file window takes part in that.
- (void)takeHanded:(NSArray<NSURL*>*)urls from:(UIViewController*)page;
- (void)removeFrom:(UIViewController*)page;
// Unpacks the app did not live to finish, other than one into this game: {folder, archive}. They take up room.
- (NSArray<NSDictionary<NSString*, NSString*>*>*)unfinishedUnpacks;
- (void)deleteUnfinishedFrom:(UIViewController*)page;

// From the game to the app's pages: the game stands still and is silent until goBackFrom:.
- (void)goHome;
- (void)goBackFrom:(UIViewController*)page;

// Opens the game screen and starts the engine in it.
- (void)playFrom:(UIViewController*)page;

#if TARGET_OS_SIMULATOR
// For the screenshot run, which has no Files picker.
- (void)useFolderAtPath:(NSString*)path;
- (void)pickPaths:(NSArray<NSString*>*)paths from:(UIViewController*)page;
- (void)openPickerFor:(NSString*)what from:(UIViewController*)page;  // folder, files, or menu: the question before them
#endif
@end

NS_ASSUME_NONNULL_END
