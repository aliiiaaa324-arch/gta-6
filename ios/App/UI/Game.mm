#import "Game.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "ArchiveImport.h"
#import "CodeDesk.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "EngineBridge.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "Theme.h"

#include "ArchiveExtract.h"

NSNotificationName const VIaGameDidChange = @"VIaGameDidChange";

using via::app::ns_of;

static NSString* const kBookmarkKey = @"via.gameFolderBookmark";
// The game unpacked from an archive, as a path relative to Documents: the container's absolute path changes when the app is installed or
// signed again.
static NSString* const kUnpackedKey = @"via.extractedGameRel";
// A folder unpacked from an archive can hold the package deeper than a folder picked by hand (Release/Game/...).
static const int kUnpackedScanDepth = 4;

@interface VIaGame () <UIDocumentPickerDelegate>
@end

@implementation VIaGame {
    NSURL* _folder;       // security-scoped; access stays open while the engine may read it
    NSString* _rel;       // of an unpacked game: its folder, relative to Documents
    via::app::Scan _scan;
    __weak UIViewController* _page;  // where a picker is open
    void (^_done)(BOOL);
    __weak UIDocumentPickerViewController* _archivePicker;
}

+ (instancetype)shared {
    static VIaGame* game;  // main thread only
    if (!game) {
        game = [VIaGame new];
        [NSNotificationCenter.defaultCenter addObserver:game selector:@selector(lookAgain) name:UIApplicationDidBecomeActiveNotification object:nil];
        [game openLast];  // last: whoever hears of the opened game comes back here for it
    }
    return game;
}

- (NSString*)name { return _folder.lastPathComponent; }
- (BOOL)unpacked { return _rel != nil; }
- (const via::app::Scan&)scan { return _scan; }
- (void)changed { [NSNotificationCenter.defaultCenter postNotificationName:VIaGameDidChange object:nil]; }

#pragma mark - the folder

- (void)openLast {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    if (NSString* rel = [d stringForKey:kUnpackedKey]; rel.length) {
        NSString* path = [VIaArchiveImporter absolutePathForRelative:rel];
        BOOL isFolder = NO;
        if (path.length && [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&isFolder] && isFolder) {
            [self use:[NSURL fileURLWithPath:path isDirectory:YES] unpacked:rel];
            return;
        }
        [VIaLog warn:@"The unpacked game %@ is gone; forgotten", rel];
        [d removeObjectForKey:kUnpackedKey];
    }
    NSData* bookmark = [d dataForKey:kBookmarkKey];
    if (!bookmark) return;
    BOOL stale = NO;
    NSError* error = nil;
    NSURL* url = [NSURL URLByResolvingBookmarkData:bookmark options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:&error];
    if (!url) [VIaLog error:@"The game folder chosen earlier cannot be opened: %@", error.localizedDescription];
    else if (stale) [VIaLog warn:@"The game folder chosen earlier has moved; choose it again if it does not open"];
    if (url) [self use:url unpacked:nil];
}

- (void)use:(NSURL*)url unpacked:(nullable NSString*)rel {
    if (_folder && !_rel) [_folder stopAccessingSecurityScopedResource];
    _folder = url;
    _rel = [rel copy];
    _storedBytes = 0;
    if (!_rel && ![url startAccessingSecurityScopedResource])  // the app's own folders need no scope
        [VIaLog warn:@"iOS gave no access rights for %@; reading it may fail", url.lastPathComponent];
    [self look];
    [VIaLog add:@"%@ %@: %@", _rel ? @"Unpacked game" : @"Game folder", url.lastPathComponent,
                _unpackUnfinished ? @"unpacking did not finish" : _scan.ready() ? @"ready" : @"not ready"];
    for (const std::string& p : _scan.problems) [VIaLog error:@"Game files: %@", ns_of(p)];
    if ([VIaDeveloperMode isDeveloperBuild]) [VIaCodeDesk.shared useShaderFolder:ns_of(_scan.shader_dir)];
    if (_rel) [self countStoredBytes];
    [self changed];
}

- (void)look {
    _scan = via::app::scan_game_folder(_folder.fileSystemRepresentation, _rel ? kUnpackedScanDepth : 1);
    _unpackUnfinished = _rel && [NSFileManager.defaultManager fileExistsAtPath:[_folder.path stringByAppendingPathComponent:@(via::app::kIncompleteMarker)]];
}

- (void)lookAgain {
    if (!_folder || _playing || [VIaArchiveImporter isRunning]) return;
    const std::string shaders = _scan.shader_dir;
    [self look];
    if (shaders != _scan.shader_dir && [VIaDeveloperMode isDeveloperBuild]) [VIaCodeDesk.shared useShaderFolder:ns_of(_scan.shader_dir)];
    [self changed];
}

- (void)countStoredBytes {
    NSString* rel = _rel;
    NSString* path = [VIaArchiveImporter absolutePathForRelative:rel];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{  // tens of thousands of files
        const uint64_t bytes = [VIaArchiveImporter bytesUnderPath:path];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (![self->_rel isEqualToString:rel]) return;  // another game was chosen meanwhile
            self->_storedBytes = bytes;
            [self changed];
        });
    });
}

#pragma mark - adding

- (void)addFrom:(UIViewController*)page done:(void (^)(BOOL))done {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Where is your game?"
                                                               message:@"A folder stays where it is and is only read. A ZIP or RAR is unpacked into this app's storage, so it needs the room."
                                                        preferredStyle:UIAlertControllerStyleActionSheet];
    [a addAction:[UIAlertAction actionWithTitle:@"In a folder" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self pick:@[ UTTypeFolder ] from:page done:done];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"In a ZIP or RAR" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self addArchiveFrom:page done:done];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { done(NO); }]];
    [page presentViewController:a animated:YES completion:nil];
}

// Several files can be picked at once: the parts of a RAR (Game.part1.rar ..., or Game.rar with Game.r00 ...).
- (void)addArchiveFrom:(UIViewController*)page done:(void (^)(BOOL))done {
    _archivePicker = [self pick:@[ UTTypeData ] from:page done:done];
    _archivePicker.allowsMultipleSelection = YES;
}

- (UIDocumentPickerViewController*)pick:(NSArray<UTType*>*)types from:(UIViewController*)page done:(void (^)(BOOL))done {
    // Opened in place, so an archive of 100 GB is not copied to be looked at.
    UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types asCopy:NO];
    picker.delegate = self;
    _page = page;
    _done = [done copy];
    [page presentViewController:picker animated:YES completion:nil];
    return picker;
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)picker { [self end:NO]; }

- (void)documentPicker:(UIDocumentPickerViewController*)picker didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    UIViewController* page = _page;
    if (!urls.count || !page) return [self end:NO];
    // UIKit drops what is presented while the picker still slides away.
    if (picker == _archivePicker) {
        [self whenFree:page tries:30 then:^{ [self importArchives:urls from:page sure:NO]; }];
        return;
    }
    NSURL* url = urls.firstObject;
    [self use:url unpacked:nil];
    NSError* error = nil;
    NSData* bookmark = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
    if (!bookmark) [VIaLog error:@"This folder cannot be remembered for the next launch: %@", error.localizedDescription];
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d setObject:bookmark forKey:kBookmarkKey];
    [d removeObjectForKey:kUnpackedKey];
    [self whenFree:page tries:30 then:^{ [self end:YES]; }];
}

- (void)end:(BOOL)added {
    void (^done)(BOOL) = _done;
    _done = nil;
    if (done) done(added);
}

- (void)whenFree:(UIViewController*)page tries:(int)tries then:(dispatch_block_t)block {
    const BOOL free = !page.presentedViewController || tries <= 0;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>((free ? 0.3 : 0.1) * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        if (free) block();
        else [self whenFree:page tries:tries - 1 then:block];
    });
}

- (void)importArchives:(NSArray<NSURL*>*)urls from:(UIViewController*)page sure:(BOOL)sure {
    [VIaArchiveImporter importURLs:urls from:page existingRel:_rel autoConfirm:sure completion:^(NSString* rel) {
        NSString* path = [VIaArchiveImporter absolutePathForRelative:rel ?: @""];
        if (path.length) {
            [self use:[NSURL fileURLWithPath:path isDirectory:YES] unpacked:rel];
            NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
            [d setObject:rel forKey:kUnpackedKey];
            [d removeObjectForKey:kBookmarkKey];
        }
        [self end:path.length > 0];
    }];
}

#if TARGET_OS_SIMULATOR
- (void)useFolderAtPath:(NSString*)path { [self use:[NSURL fileURLWithPath:path isDirectory:YES] unpacked:nil]; }
- (void)importArchiveAtPath:(NSString*)path from:(UIViewController*)page { [self importArchives:@[ [NSURL fileURLWithPath:path] ] from:page sure:YES]; }
#endif

#pragma mark - removing

- (void)removeFrom:(UIViewController*)page {
    if (!_rel) return [self forgetDeleting:NO from:page];
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Remove this game?"
                         message:[NSString stringWithFormat:@"“%@” is stored inside GTA VI Port%@. Delete its files to get the space back, or keep them "
                                                            @"(the Files app shows them under GTA VI Port, Games) and only remove the game from this page.",
                                                            self.name, _storedBytes ? [NSString stringWithFormat:@" (%@)", [VIaTheme formatBytes:_storedBytes]] : @""]
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete files" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) { [self forgetDeleting:YES from:page]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Keep files" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [self forgetDeleting:NO from:page]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [page presentViewController:a animated:YES completion:nil];
}

- (void)forgetDeleting:(BOOL)deleting from:(UIViewController*)page {
    NSString* rel = _rel;
    if (!rel) [_folder stopAccessingSecurityScopedResource];
    _folder = nil;
    _rel = nil;
    _scan = {};
    _unpackUnfinished = NO;
    _storedBytes = 0;
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d removeObjectForKey:kBookmarkKey];
    [d removeObjectForKey:kUnpackedKey];
    [VIaLog add:@"Game removed%@", deleting ? @", deleting its unpacked files" : @""];
    if ([VIaDeveloperMode isDeveloperBuild]) [VIaCodeDesk.shared useShaderFolder:nil];
    [self changed];
    if (deleting && rel) [self deleteUnpacked:@[ rel ] from:page];
}

- (void)deleteUnpacked:(NSArray<NSString*>*)rels from:(UIViewController*)page {
    __weak UIViewController* weakPage = page;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{  // tens of GB in many files take a while
        BOOL all = YES;
        for (NSString* rel in rels) all = [VIaArchiveImporter deleteGameAtRelative:rel] && all;
        dispatch_async(dispatch_get_main_queue(), ^{
            [self changed];
            if (all) return;
            UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Some files could not be deleted"
                                                                       message:@"Remove the rest in the Files app: GTA VI Port, then Games."
                                                                preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
            [weakPage presentViewController:a animated:YES completion:nil];
        });
    });
}

- (NSArray<NSDictionary<NSString*, NSString*>*>*)unfinishedUnpacks {
    NSMutableArray* out = [NSMutableArray new];
    if ([VIaArchiveImporter isRunning]) return out;
    for (const auto& u : via::app::find_unfinished_unpacks([VIaArchiveImporter gamesRootPath].fileSystemRepresentation)) {
        NSString* folder = ns_of(u.dir).lastPathComponent;
        if (!folder.length || [[@"Games" stringByAppendingPathComponent:folder] isEqualToString:_rel]) continue;
        [out addObject:@{@"folder" : folder, @"archive" : ns_of(u.archive)}];
    }
    return out;
}

- (void)deleteUnfinishedFrom:(UIViewController*)page {
    NSArray<NSString*>* folders = [[self unfinishedUnpacks] valueForKey:@"folder"];
    if (!folders.count) return;
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Delete the unfinished files?"
                         message:[NSString stringWithFormat:@"“%@” is removed from GTA VI Port's storage. The archive it came from is not touched.",
                                                            [folders componentsJoinedByString:@"”, “"]]
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        NSMutableArray<NSString*>* rels = [NSMutableArray new];
        for (NSString* f in folders) [rels addObject:[@"Games" stringByAppendingPathComponent:f]];
        [self deleteUnpacked:rels from:page];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [page presentViewController:a animated:YES completion:nil];
}

#pragma mark - playing

- (void)playFrom:(UIViewController*)page {
    if (_playing || !_scan.ready()) return;
    NSString* package = ns_of(_scan.package_dir);
    NSString* program = ns_of(_scan.executables.front());
    NSString* shaders = _scan.shader_dir.empty() ? nil : ns_of(_scan.shader_dir);
    UIViewController* below = page.tabBarController ?: page;
    if (below.presentedViewController) return [below dismissViewControllerAnimated:YES completion:^{ [self playFrom:page]; }];
    VIaGameViewController* screen = [VIaGameViewController new];
    screen.modalPresentationStyle = UIModalPresentationFullScreen;
    [below presentViewController:screen animated:YES completion:^{
        [VIaLog add:@"Play: starting the engine for %@", package.lastPathComponent];
        self->_playing = YES;
        [screen engineStarting];
        [self changed];
        [VIaEngineBridge launchWithPackageDir:package executable:program shaderDir:shaders metalLayer:(__bridge void*)screen.surface.metalLayer
                                   completion:^(NSString* error) {
            if (error) [VIaLog error:@"Could not start: %@", error];
            else [VIaLog add:@"The engine ended normally"];
            self->_playing = NO;
            [below dismissViewControllerAnimated:YES completion:^{
                [self changed];
                if (!error) return;
                UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Could not play the game" message:error preferredStyle:UIAlertControllerStyleAlert];
                [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
                [below presentViewController:a animated:YES completion:nil];
            }];
        }];
    }];
}

@end
