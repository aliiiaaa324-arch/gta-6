#pragma once

// The import of an archive: the files the user picked in the Files app (one ZIP, one RAR, or the parts of a RAR) are
// checked, the user confirms what will be unpacked, and the archive is unpacked into the app's own storage with a progress sheet
// that can be cancelled. The unpacking itself is ArchiveExtract.cpp (plain C++, tested on a host); this file is the UIKit around it.
//
// Where things go: <Documents>/Games/<name>/ (the Files app shows it under the app's name; excluded from backups). The archive itself
// is read where it is and never changed or deleted. There is no download and no Torrent in this app: the files come from the
// user's own storage.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaArchiveImporter : NSObject

// Starts the whole flow for the picked files (security-scoped URLs from the document picker; access is opened here and closed at the
// end). `existingRel` is the folder (relative to Documents) of a game unpacked earlier, or nil: the user is then asked whether to add
// the archive's files to that game or to replace it, unless `merge` says to add them. `autoConfirm` skips the confirmation question (the Simulator screenshot run).
// `completion` runs once on the main queue with the Documents-relative folder of the game, or nil when nothing was unpacked
// (cancelled, refused or failed; the user has been told why).
+ (void)importURLs:(NSArray<NSURL*>*)urls
              from:(UIViewController*)presenter
       existingRel:(nullable NSString*)existingRel
             merge:(BOOL)merge
       autoConfirm:(BOOL)autoConfirm
        completion:(void (^)(NSString* _Nullable rel))completion;

+ (NSString*)documentsPath;
+ (NSString*)gamesRootPath;                                  // <Documents>/Games (created on demand, excluded from backups)
+ (NSString*)uniqueFolderNamed:(NSString*)base;              // a name under Games that is not taken
+ (NSString*)absolutePathForRelative:(NSString*)rel;         // nil-safe: "" when rel is empty or climbs out of Documents
+ (BOOL)isRunning;                                           // an import is on screen (its folder has the marker of an unfinished unpack)
// Removes an unpacked game folder (only folders under Games/). NO when it could not be removed.
+ (BOOL)deleteGameAtRelative:(NSString*)rel;
// Total size of the files under a folder, for "stored in the app". Walks the tree: call it off the main thread.
+ (uint64_t)bytesUnderPath:(NSString*)path;

@end

NS_ASSUME_NONNULL_END
