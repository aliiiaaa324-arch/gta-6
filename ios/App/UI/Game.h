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

// Asks for a folder, a ZIP or the parts of a RAR, or data files, over `page`. `done` gets YES when a game was added. A data file picked as an
// archive is put in as a data file, and the other way round.
- (void)addFrom:(UIViewController*)page done:(void (^)(BOOL added))done;
- (void)addArchiveFrom:(UIViewController*)page done:(void (^)(BOOL added))done;
// Any files and folders, into the game that lies in the app's storage, or as the beginning of one there.
- (void)addFilesFrom:(UIViewController*)page done:(void (^)(BOOL added))done;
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
- (void)importArchiveAtPath:(NSString*)path from:(UIViewController*)page;
#endif
@end

NS_ASSUME_NONNULL_END
