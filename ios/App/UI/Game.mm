#import "Game.h"

#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "ArchiveImport.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "PickerFix.h"
#import "Shaders.h"
#import "Theme.h"

#include "AddFiles.h"
#include "ArchiveExtract.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

NSNotificationName const VIaGameDidChange = @"VIaGameDidChange";

using via::app::ns_of;

static NSString* const kBookmarkKey = @"via.gameFolderBookmark";
// The game unpacked from an archive, as a path relative to Documents: the container's absolute path changes when the app is installed or
// signed again.
static NSString* const kUnpackedKey = @"via.extractedGameRel";
static NSString* const kPassedOverKey = @"via.droppedPassedOver";  // the key of what lies in the app's folder and was not wanted
static NSString* const kLeftKey = @"via.gamesLeft";                 // unpacked games that were removed from the app with their files kept
// The package can lie deeper than the folder that was picked or unpacked (Release/Game/...).
static const int kScanDepth = 6;
#if TARGET_OS_SIMULATOR
static NSString* const kSureKey = @"via-sure";  // a launch argument of the tests: nobody is there to answer
static BOOL Sure(void) { return [NSUserDefaults.standardUserDefaults boolForKey:kSureKey]; }
#else
static BOOL Sure(void) { return NO; }
#endif
// The steps of adding a game happen half in iOS's own window, which speaks the phone's language.
static NSString* Say(NSString* english, NSString* arabic) { return [NSLocale.preferredLanguages.firstObject hasPrefix:@"ar"] ? arabic : english; }
// The name the Files app shows the app's folder under: the developer build has one of its own, and a signing tool may give another.
static NSString* AppName(void) { return [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?: @VIA_APP_NAME; }
// Tenths of a second to wait for the person to close what an import told them, before the next step asks for the screen.
static const int kUntilRead = 6000;

// The ZIP and RAR files of a folder that really are some.
static NSArray<NSString*>* ArchivesIn(NSString* folder) {
    NSMutableArray<NSString*>* out = [NSMutableArray new];
    for (const std::string& p : via::app::archives_in(folder.fileSystemRepresentation, kScanDepth))
        if (via::app::sniff_archive_file(p) != via::app::ArchiveKind::Unknown) [out addObject:ns_of(p)];
    return out;
}

static NSArray<NSArray<NSURL*>*>* SetsOf(NSArray<NSURL*>* archives) {
    std::vector<std::string> paths;
    NSMutableDictionary<NSString*, NSURL*>* urls = [NSMutableDictionary new];  // the picked ones carry the right to be read
    for (NSURL* u in archives) {
        urls[ns_of(via::app::std_of(u.path))] = u;
        paths.push_back(via::app::std_of(u.path));
    }
    NSMutableArray* out = [NSMutableArray new];
    for (const std::vector<std::string>& set : via::app::archive_sets(paths)) {
        NSMutableArray<NSURL*>* one = [NSMutableArray new];
        for (const std::string& p : set)
            if (NSURL* u = urls[ns_of(p)]) [one addObject:u];
        if (one.count) [out addObject:one];
    }
    return out;
}

static NSArray<NSURL*>* UrlsOf(NSArray<NSString*>* paths) {
    NSMutableArray<NSURL*>* out = [NSMutableArray new];
    for (NSString* p in paths) [out addObject:[NSURL fileURLWithPath:p]];
    return out;
}

@interface VIaGame () <UIDocumentPickerDelegate>
@end

@implementation VIaGame {
    NSURL* _folder;       // security-scoped; access stays open while the engine may read it
    NSString* _rel;       // of an unpacked game: its folder, relative to Documents
    via::app::Scan _scan;
    __weak UIViewController* _page;  // where a picker is open
    void (^_done)(BOOL);
    via::app::FileReport _files;
    dispatch_queue_t _checks;
    std::shared_ptr<std::atomic<bool>> _stopCheck;  // of the newest one
    NSMutableArray<dispatch_block_t>* _whenChecked;
    VIaGameViewController* _screen;                 // of the game that runs, also while it is not shown
    BOOL _away;
    VIaPicking _picking;              // what the file window is open for
    CFTimeInterval _pickerOpened;
    NSMutableArray<NSURL*>* _copies;  // what iOS copied for the app: its own, and gone at the end of the adding
    std::vector<std::string> _taken;  // of the last adding: what came in whole
    NSString* _dropped;  // the key of what lay in the app's folder a moment ago
    BOOL _lookingForDropped;
    BOOL _allUnpacked;                // every archive of the last adding
    NSMutableArray<NSURL*>* _open;    // picked folders that are read until the end of the adding
}

+ (instancetype)shared {
    static VIaGame* game;  // main thread only
    if (!game) {
        game = [VIaGame new];
        game->_open = [NSMutableArray new];
        game->_copies = [NSMutableArray new];
        [NSNotificationCenter.defaultCenter addObserver:game selector:@selector(lookAgain) name:UIApplicationDidBecomeActiveNotification object:nil];
        [game openLast];  // last: whoever hears of the opened game comes back here for it
    }
    return game;
}

- (NSString*)name { return _folder.lastPathComponent; }
- (BOOL)unpacked { return _rel != nil; }
- (const via::app::Scan&)scan { return _scan; }
- (const via::app::FileReport&)files { return _files; }
- (BOOL)paused { return _playing && _away; }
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
    if (_rel) [self countStoredBytes];
    [self changed];
}

- (void)look {
    _scan = via::app::scan_game_folder(_folder.fileSystemRepresentation, kScanDepth);
    if (_rel && !_playing && !_scan.package_dir.empty())
        if (const std::vector<std::string> done = via::app::put_names_right(_scan.package_dir); !done.empty()) {
            for (const std::string& d : done) [VIaLog add:@"Game files: %@", ns_of(d)];
            _scan = via::app::scan_game_folder(_folder.fileSystemRepresentation, kScanDepth);
        }
    _unpackUnfinished = _rel && [NSFileManager.defaultManager fileExistsAtPath:[_folder.path stringByAppendingPathComponent:@(via::app::kIncompleteMarker)]];
    if (_rel && !_playing && !_unpackUnfinished && _scan.ready())
        if (const std::vector<std::string> done = via::app::put_in_place(_folder.fileSystemRepresentation, _scan.package_dir, _scan.executables.front()); !done.empty()) {
            for (const std::string& d : done) [VIaLog add:@"Game files: %@", ns_of(d)];
            _scan = via::app::scan_game_folder(_folder.fileSystemRepresentation, kScanDepth);
        }
    [self checkFilesThen:^{}];
}

- (void)checkFilesThen:(dispatch_block_t)done {
    if (_stopCheck) *_stopCheck = true;
    if (!_whenChecked) _whenChecked = [NSMutableArray new];
    [_whenChecked addObject:[done copy]];
    if (!_scan.ready()) {
        _files = {};
        return [self checked];
    }
    if (!_checks) _checks = dispatch_queue_create("game files", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    const auto stop = std::make_shared<std::atomic<bool>>(false);
    _stopCheck = stop;
    const std::string package = _scan.package_dir, program = _scan.executables.front();
    dispatch_async(_checks, ^{
        const via::app::FileReport report = via::app::check_files(package, program, true, [stop] { return stop->load(); });
        dispatch_async(dispatch_get_main_queue(), ^{
            if (stop->load()) return;  // a newer one says it
            const BOOL news = !(self->_files.faults == report.faults) || self->_files.known != report.known;
            self->_files = report;
            if (news) for (const via::app::FileFault& f : report.faults) [VIaLog warn:@"Game files: %@", ns_of(via::app::fault_text(f))];
            if (news) [self changed];
            [self checked];
        });
    });
}

- (void)checked {
    NSArray<dispatch_block_t>* all = _whenChecked;
    _whenChecked = nil;
    for (dispatch_block_t done in all) done();
}

- (void)lookAgain {
    if (!_folder || _playing || [VIaArchiveImporter isRunning]) return;
    [self look];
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

// Runs `work` beside the main thread while the person sees that something goes on: a file in iCloud is fetched before its first byte is there.
- (void)wait:(NSString*)title from:(UIViewController*)page work:(dispatch_block_t)work then:(dispatch_block_t)then {
    const auto stopped = std::make_shared<bool>(false);
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:@"A large folder, or a file that is still in iCloud, takes longer." preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) {
        *stopped = true;
        [self end:NO];
    }]];
    [page presentViewController:a animated:YES completion:^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            work();
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!*stopped) [a dismissViewControllerAnimated:YES completion:then];
            });
        });
    }];
}

- (void)addFrom:(UIViewController*)page done:(void (^)(BOOL))done {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:Say(@"Add game files", @"أضف ملفات اللعبة")
                                                               message:Say(@"For the whole folder: tap your game's folder, then Open at the top. Tick nothing in it, the app finds every file by itself and makes the shaders. A ZIP, a RAR or single files go into this app's storage.",
                                                                           @"للمجلد كامل: اضغط على مجلد اللعبة عشان تدخله، ثم اضغط «فتح» فوق. لا تحدد ولا ملف، التطبيق يلقاها كلها بنفسه.")
                                                        preferredStyle:UIAlertControllerStyleActionSheet];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"The whole game folder", @"مجلد اللعبة كامل") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self pick:VIaPickingFolder from:page done:done];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"A ZIP, a RAR or single files", @"ملف ZIP أو RAR أو ملفات مفردة") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self pick:VIaPickingFiles from:page done:done];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"With the Files app", @"من تطبيق الملفات، بدون زر «فتح»") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self whenFree:page tries:30 then:^{ [self tellOfFilesAppFrom:page done:done]; }];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { done(NO); }]];
    [page presentViewController:a animated:YES completion:nil];
}

- (void)tellOfFilesAppFrom:(UIViewController*)page done:(void (^)(BOOL))done {
    [VIaArchiveImporter gamesRootPath];  // the Files app shows no folder of an app that is empty
    UIAlertController* a = [UIAlertController alertControllerWithTitle:Say(@"With the Files app", @"من تطبيق الملفات")
                                                               message:Say([NSString stringWithFormat:@"Move your game into On My iPhone, %@: its folder, its files, or the ZIP or RAR as it is. Then come back here, and the app takes it from there. Or hold your finger on the ZIP or RAR, then Share, then %@.", AppName(), AppName()],
                                                                           [NSString stringWithFormat:@"اضغط مطوّل على مجلد اللعبة، ثم «نقل»، ثم «على الـ iPhone»، ثم %@. بعدها ارجع هنا، والتطبيق ياخذه بنفسه.", AppName()])
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"Open Files", @"افتح الملفات") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [NSUserDefaults.standardUserDefaults removeObjectForKey:kPassedOverKey];
        NSURLComponents* place = [NSURLComponents componentsWithURL:[NSURL fileURLWithPath:[VIaArchiveImporter documentsPath] isDirectory:YES] resolvingAgainstBaseURL:NO];
        place.scheme = @"shareddocuments";
        [UIApplication.sharedApplication openURL:place.URL options:@{} completionHandler:^(BOOL opened) {
            if (!opened) [VIaLog warn:@"The Files app did not open by itself"];
        }];
        done(NO);
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { done(NO); }]];
    [page presentViewController:a animated:YES completion:nil];
}

// Files cannot go into a folder of the person's own: a game in the app's storage begins with them, if that is what they want.
- (void)askToBeginFrom:(UIViewController*)page then:(void (^)(BOOL yes))then {
    if (_folder && !_rel) {
        UIAlertController* a = [UIAlertController
            alertControllerWithTitle:@"This game is in a folder of yours"
                             message:[NSString stringWithFormat:@"The app only reads “%@”. Put the file into it in the Files app and press Check. Or begin a game in the app's storage with single files; your folder stays as it is.", self.name]
                      preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"Begin a game in the app" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { then(YES); }]];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { then(NO); }]];
        [page presentViewController:a animated:YES completion:nil];
        return;
    }
    then(YES);
}

- (void)pick:(VIaPicking)what from:(UIViewController*)page done:(void (^)(BOOL))done {
    _page = page;
    _done = [done copy];
    _picking = what;
    [self whenFree:page tries:30 then:^{ [self showPicker]; }];
}

- (void)showPicker {
    UIViewController* page = _page;
    if (!page) return [self end:NO];
    UIDocumentPickerViewController* picker = VIaFilePicker(_picking, _picking == VIaPickingFolder ? @[ UTTypeFolder ] : @[ UTTypeData, UTTypeFolder ]);
    picker.delegate = self;
    _pickerOpened = CACurrentMediaTime();
    [page presentViewController:picker animated:YES completion:nil];
}

// Until the window has answered once, closing it may mean that its Open button did nothing: iOS does not tell the app.
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)picker {
    UIViewController* page = _page;
    [VIaLog add:@"File window: closed after %.0f seconds with nothing chosen", CACurrentMediaTime() - _pickerOpened];
    if (!page || VIaPickerAnswered(_picking)) return [self end:NO];
    void (^const done)(BOOL) = _done;
    const VIaPicking what = _picking;
    if (CACurrentMediaTime() - _pickerOpened > 4) VIaNextPickerWay(what);  // long enough to have pressed Open: the next window asks another way
    UIAlertController* a = [UIAlertController alertControllerWithTitle:Say(@"Did Open not answer?", @"زر «فتح» ما رد؟")
                                                               message:Say(@"Some signing tools leave an app whose Open button does nothing. There are other ways to ask iOS for your files, and the app remembers the one that works.",
                                                                           @"بعض برامج التوقيع تخلي زر «فتح» ما يشتغل. التطبيق يجرب طريقة ثانية الحين، ويحفظ اللي تضبط.")
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"Try another way", @"جرب طريقة ثانية") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self pick:what from:page done:done];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"Without that button", @"بدون زر «فتح»") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        self->_done = nil;
        [self whenFree:page tries:30 then:^{ [self tellOfFilesAppFrom:page done:done]; }];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:Say(@"I closed it myself", @"أنا سكرتها") style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self end:NO]; }]];
    [self whenFree:page tries:30 then:^{ [page presentViewController:a animated:YES completion:nil]; }];
}

- (void)documentPicker:(UIDocumentPickerViewController*)picker didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    UIViewController* page = _page;
    [VIaLog add:@"File window: %lu chosen", (unsigned long)urls.count];
    if (!urls.count || !page) return [self end:NO];
    VIaPickerDidAnswer(_picking);
    [self noteCopies:urls];
    // UIKit drops what is presented while the picker still slides away.
    [self whenFree:page tries:30 then:^{ [self take:urls from:page sure:Sure()]; }];
}

// iOS puts its copies for the app into the app's own folders, and never takes them away again.
- (void)noteCopies:(NSArray<NSURL*>*)urls {
    for (NSURL* u in urls)
        if ([self isCopy:u]) [_copies addObject:u];
}

- (BOOL)isCopy:(NSURL*)url {
    NSString* const path = url.path.stringByResolvingSymlinksInPath;
    for (NSString* place in @[ NSTemporaryDirectory(), [[VIaArchiveImporter documentsPath] stringByAppendingPathComponent:@"Inbox"], [NSHomeDirectory() stringByAppendingPathComponent:@"Library"] ])
        if ([path hasPrefix:[place.stringByResolvingSymlinksInPath.stringByStandardizingPath stringByAppendingString:@"/"]]) return YES;
    return NO;
}

- (void)takeHanded:(NSArray<NSURL*>*)urls from:(UIViewController*)page {
    [VIaLog add:@"%lu file%@ handed over by another app", (unsigned long)urls.count, urls.count == 1 ? @"" : @"s"];
    [self noteCopies:urls];
    [self whenFree:page tries:30 then:^{
        if (self->_playing || self->_done || [VIaArchiveImporter isRunning]) return [VIaLog warn:@"The app is busy with a game; the files were not taken"];
        self->_done = ^(BOOL) {};
        [self take:urls from:page sure:NO];
    }];
}

// A folder that iOS copied for the app becomes the game as it is: moved, not copied once more.
- (void)keepCopy:(NSURL*)url from:(UIViewController*)page {
    NSString* const from = url.path;
    __block NSArray<NSString*>* archives = nil;
    __block BOOL ready = NO;
    [self wait:@"Looking for the game" from:page work:^{
        ready = via::app::scan_game_folder(from.fileSystemRepresentation, kScanDepth).ready();
        if (!ready) archives = ArchivesIn(from);
    } then:^{
        if (!ready && archives.count) return [self importArchives:UrlsOf(archives) with:@[] from:page sure:NO];
        if (!ready || self->_rel) return [self askToBeginFrom:page then:^(BOOL yes) {
            if (yes) [self addPicked:@[ url ] from:page];
            else [self end:NO];
        }];
        [VIaArchiveImporter gamesRootPath];
        NSString* const rel = [@"Games" stringByAppendingPathComponent:[VIaArchiveImporter uniqueFolderNamed:url.lastPathComponent]];
        NSError* error = nil;
        if (![NSFileManager.defaultManager moveItemAtPath:from toPath:[VIaArchiveImporter absolutePathForRelative:rel] error:&error])
            return [self tell:@"Not added" text:error.localizedDescription from:page then:^{ [self end:NO]; }];
        [self useStored:rel];
        [self end:YES];
    }];
}

// A folder of the person's own: read where it is.
- (void)takeFolder:(NSURL*)url from:(UIViewController*)page {
    if ([url startAccessingSecurityScopedResource]) [_open addObject:url];  // until the end
    NSMutableArray<NSString*>* archives = [NSMutableArray new];
    __block BOOL ready = NO, files = NO;
    [self wait:@"Looking for the game" from:page work:^{
        // What it finds is read again in a moment, by then without waiting for iCloud or a drive.
        [[NSFileCoordinator new] coordinateReadingItemAtURL:url options:NSFileCoordinatorReadingWithoutChanges error:nil byAccessor:^(NSURL* here) {
            const via::app::Scan scan = via::app::scan_game_folder(here.fileSystemRepresentation, kScanDepth);
            ready = scan.ready();
            files = scan.layout == via::app::Layout::XboxPackage;
            if (!ready) [archives addObjectsFromArray:ArchivesIn(here.path)];
        }];
    } then:^{
        if (!ready && self->_folder && !archives.count) {  // the game that is there stays
            if (files && self->_rel) return [self addPicked:@[ url ] from:page];
            return [self tell:@"No game in this folder" text:@"Pick the folder that holds the game's .exe and shaders.rpf, however deep they lie in it." from:page then:^{ [self end:NO]; }];
        }
        if (!ready && archives.count) return [self offer:archives from:page];
        [self use:url unpacked:nil];
        NSError* error = nil;
        NSData* bookmark = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
        if (!bookmark) [VIaLog error:@"This folder cannot be remembered for the next launch: %@", error.localizedDescription];
        NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
        [d setObject:bookmark forKey:kBookmarkKey];
        [d removeObjectForKey:kUnpackedKey];
        [self end:YES];
    }];
}

// The folder a download went into often holds the parts of an archive and not the game itself.
- (void)offer:(NSArray<NSString*>*)archives from:(UIViewController*)page {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"The game is still packed"
        message:[NSString stringWithFormat:@"This folder holds “%@”%@. Unpack it into the app's storage?", archives.firstObject.lastPathComponent, archives.count > 1 ? @" and more like it" : @""]
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Unpack" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [self importArchives:UrlsOf(archives) with:@[] from:page sure:NO]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self end:NO]; }]];
    [page presentViewController:a animated:YES completion:nil];
}

- (void)end:(BOOL)added {
    for (NSURL* u in _open) [u stopAccessingSecurityScopedResource];
    [_open removeAllObjects];
    if (NSArray<NSURL*>* const copies = [_copies copy]; copies.count) {
        [_copies removeAllObjects];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            for (NSURL* u in copies) [NSFileManager.defaultManager removeItemAtURL:u error:nil];
        });
    }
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

// `others` go into the game that was unpacked.
- (void)importArchives:(NSArray<NSURL*>*)urls with:(NSArray<NSURL*>*)others from:(UIViewController*)page sure:(BOOL)sure {
    _allUnpacked = YES;
    // What was there and cannot be played waits for the rest of its files.
    [self importSets:SetsOf(urls) merge:_rel && !_scan.ready() sure:sure clean:NO from:page then:^(BOOL added) {
        if (!added) return [self end:NO];
        if (others.count) return [self whenFree:page tries:kUntilRead then:^{ [self addPicked:others from:page]; }];
        [self unpackInnerFrom:page rounds:3 always:NO then:^{ [self end:YES]; }];
    }];
}

// One archive after the other, all into one game. `clean`: each one is deleted once it is unpacked.
- (void)importSets:(NSArray<NSArray<NSURL*>*>*)sets merge:(BOOL)merge sure:(BOOL)sure clean:(BOOL)clean from:(UIViewController*)page then:(void (^)(BOOL added))then {
    if (!sets.count) return then(NO);
    [VIaArchiveImporter importURLs:sets.firstObject from:page existingRel:_rel merge:merge autoConfirm:sure completion:^(NSString* rel) {
        if (!rel) {
            self->_allUnpacked = NO;
            return then(NO);
        }
        if (clean) for (NSURL* u in sets.firstObject) [NSFileManager.defaultManager removeItemAtURL:u error:nil];
        if (![self useStored:rel]) return then(NO);
        NSArray* rest = [sets subarrayWithRange:NSMakeRange(1, sets.count - 1)];
        if (!rest.count) return then(YES);
        [self whenFree:page tries:kUntilRead then:^{ [self importSets:rest merge:YES sure:YES clean:clean from:page then:^(BOOL) { then(YES); }]; }];
    }];
}

// Archives that came out of an archive or with a folder: the game in the app's storage is not there before they are unpacked too. They are
// the app's own copies, so they make room afterwards.
- (void)unpackInnerFrom:(UIViewController*)page rounds:(int)rounds always:(BOOL)always then:(dispatch_block_t)then {
    if (!rounds || !_rel || (!always && (_unpackUnfinished || (_scan.ready() && _scan.shaders_rpf_bytes)))) return then();
    NSString* const folder = _folder.path;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        NSArray<NSString*>* archives = ArchivesIn(folder);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (!archives.count) return then();
            [VIaLog add:@"Packed twice: %lu more archive files in the game", (unsigned long)archives.count];
            [self whenFree:page tries:kUntilRead then:^{
                [self importSets:SetsOf(UrlsOf(archives)) merge:YES sure:YES clean:YES from:page then:^(BOOL added) {
                    if (added) [self unpackInnerFrom:page rounds:rounds - 1 always:NO then:then];
                    else then();
                }];
            }];
        });
    });
}

- (void)finishUnpackingFrom:(UIViewController*)page done:(void (^)(BOOL))done {
    // Was it an archive that came out of another one? Then it lies in the game still.
    BOOL inner = NO;
    for (const auto& u : via::app::find_unfinished_unpacks([VIaArchiveImporter gamesRootPath].fileSystemRepresentation))
        if (_rel && [ns_of(u.dir).lastPathComponent isEqualToString:_rel.lastPathComponent])
            for (NSString* a in ArchivesIn(_folder.path)) inner = inner || [a.lastPathComponent isEqualToString:ns_of(u.archive)];
    if (!inner) return [self addFrom:page done:done];
    _done = [done copy];
    [self unpackInnerFrom:page rounds:3 always:YES then:^{ [self end:YES]; }];
}

- (BOOL)useStored:(nullable NSString*)rel {
    NSString* path = [VIaArchiveImporter absolutePathForRelative:rel ?: @""];
    if (!path.length) return NO;
    [self use:[NSURL fileURLWithPath:path isDirectory:YES] unpacked:rel];
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d setObject:rel forKey:kUnpackedKey];
    [d removeObjectForKey:kBookmarkKey];
    if (NSArray<NSString*>* left = [d stringArrayForKey:kLeftKey]; [left containsObject:rel]) {
        NSMutableArray<NSString*>* rest = [left mutableCopy];
        [rest removeObject:rel];
        [d setObject:rest forKey:kLeftKey];
    }
    return YES;
}

// What was picked: archives are unpacked, a folder alone is read where it is, everything else is put in as it is.
- (void)take:(NSArray<NSURL*>*)urls from:(UIViewController*)page sure:(BOOL)sure {
    NSMutableArray<NSURL*>*archives = [NSMutableArray new], *folders = [NSMutableArray new], *others = [NSMutableArray new];
    [self wait:@"Reading what you picked" from:page work:^{
        for (NSURL* u in urls) {
            const BOOL scoped = [u startAccessingSecurityScopedResource];
            BOOL folder = NO;
            [NSFileManager.defaultManager fileExistsAtPath:u.path isDirectory:&folder];
            const BOOL packed = !folder && (via::app::is_archive_name(via::app::std_of(u.lastPathComponent)) || via::app::sniff_archive_file(u.fileSystemRepresentation) != via::app::ArchiveKind::Unknown);
            [packed ? archives : others addObject:u];
            if (folder) [folders addObject:u];
            if (scoped) [u stopAccessingSecurityScopedResource];
        }
    } then:^{
        if (urls.count == 1 && folders.count) {
            if ([self isCopy:urls.firstObject]) return [self keepCopy:urls.firstObject from:page];
            return [self takeFolder:urls.firstObject from:page];
        }
        if (archives.count) return [self importArchives:archives with:others from:page sure:sure];
        [self askToBeginFrom:page then:^(BOOL yes) {
            if (yes) [self addPicked:urls from:page];
            else [self end:NO];
        }];
    }];
}

- (void)addPicked:(NSArray<NSURL*>*)urls from:(UIViewController*)page {
    // Into the game's folder: there the files it has already are, and each one replaces the one of its name.
    NSString* const rel = _rel ?: [@"Games" stringByAppendingPathComponent:[VIaArchiveImporter uniqueFolderNamed:@"Game"]];
    NSString* const root = [VIaArchiveImporter absolutePathForRelative:rel];
    NSString* const into = _rel && !_scan.package_dir.empty() ? ns_of(_scan.package_dir) : root;
    [VIaArchiveImporter gamesRootPath];
    NSError* error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:into withIntermediateDirectories:YES attributes:nil error:&error]) {
        [self tell:@"Not added" text:error.localizedDescription from:page then:^{ [self end:NO]; }];
        return;
    }
    const auto stop = std::make_shared<std::atomic<bool>>(false);
    UIAlertController* shown = [UIAlertController alertControllerWithTitle:@"Adding files" message:@"Keep " VIA_APP_NAME " open until this is done." preferredStyle:UIAlertControllerStyleAlert];
    [shown addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { *stop = true; }]];
    [VIaDeviceInfo keepAwake:YES for:@"adding"];
    [page presentViewController:shown animated:YES completion:^{
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            via::app::Added added;
            std::vector<std::string> taken;
            for (NSURL* u in urls) {
                const BOOL scoped = [u startAccessingSecurityScopedResource];
                // Fetches a file that is still in iCloud first.
                __block via::app::Added one;
                NSError* refused = nil;
                [[NSFileCoordinator new] coordinateReadingItemAtURL:u options:0 error:&refused byAccessor:^(NSURL* here) {
                    one = via::app::add_files({here.fileSystemRepresentation}, into.fileSystemRepresentation, [stop, shown, last = 0.0](uint64_t done, uint64_t all, const std::string& name) mutable {
                        if (const double now = CACurrentMediaTime(); now - last > 0.2) {
                            last = now;
                            NSString* line = [NSString stringWithFormat:@"%@\n%@ of %@\nKeep " VIA_APP_NAME " open until this is done.", ns_of(name), [VIaTheme formatBytes:done], [VIaTheme formatBytes:all]];
                            dispatch_async(dispatch_get_main_queue(), ^{ shown.message = line; });
                        }
                        return !stop->load();
                    });
                }];
                if (scoped) [u stopAccessingSecurityScopedResource];
                if (refused) one.error = via::app::std_of(refused.localizedDescription);
                added.files += one.files;
                added.bytes += one.bytes;
                added.places.insert(added.places.end(), one.places.begin(), one.places.end());
                added.error = one.error;
                added.cancelled = one.cancelled || stop->load();
                if (!added.ok()) break;
                taken.push_back(via::app::std_of(u.path));
            }
            dispatch_async(dispatch_get_main_queue(), ^{
                self->_taken = taken;
                [self added:added to:rel sheet:shown from:page];
            });
        });
    }];
}

- (void)added:(via::app::Added)added to:(NSString*)rel sheet:(UIAlertController*)sheet from:(UIViewController*)page {
    [VIaDeviceInfo keepAwake:NO for:@"adding"];
    [VIaLog add:@"Added %d file%@ (%@) to %@", added.files, added.files == 1 ? @"" : @"s", [VIaTheme formatBytes:added.bytes], rel];
    if (!added.error.empty()) [VIaLog error:@"Adding files: %@", ns_of(added.error)];
    // Nothing came of a new game: no empty folder stays behind.
    if (!added.files && ![rel isEqualToString:_rel]) [VIaArchiveImporter deleteGameAtRelative:rel];
    else if (added.files) [self useStored:rel];
    NSString* title = added.cancelled ? @"Stopped" : added.error.empty() ? [NSString stringWithFormat:@"%d file%@ added", added.files, added.files == 1 ? @"" : @"s"] : @"Not everything was added";
    NSMutableString* text = [NSMutableString stringWithString:ns_of(added.error)];
    dispatch_block_t say = ^{
        if (added.files) {
            const std::vector<std::string>& open = self->_scan.problems.empty() ? self->_scan.missing : self->_scan.problems;
            if (text.length) [text appendString:@"\n\n"];
            if (self->_scan.ready() && self->_scan.missing.empty())
                [text appendString:self->_files.whole() ? @"All files of the game are there and whole." : self->_files.faults.empty() ? @"The files that start the game are there." : ns_of(via::app::faults_text(self->_files))];
            else if (self->_scan.ready()) [text appendFormat:@"Still missing: %@. You can add more at any time.", ns_of(open.front())];
            else [text appendFormat:@"%@ You can add more at any time.", ns_of(open.empty() ? "" : open.front())];
        }
        [self tell:title text:text from:page then:^{ [self end:added.files > 0]; }];
    };
    const auto looked = ^(dispatch_block_t then) {
        if (!added.files) return then();
        [self unpackInnerFrom:page rounds:added.ok() ? 3 : 0 always:NO then:^{ [self whenFree:page tries:kUntilRead then:^{ [self checkFilesThen:then]; }]; }];
    };
    if (sheet.presentingViewController && !sheet.isBeingDismissed) [sheet dismissViewControllerAnimated:YES completion:^{ looked(say); }];
    else [self whenFree:page tries:30 then:^{ looked(say); }];
}

- (void)tell:(NSString*)title text:(NSString*)text from:(UIViewController*)page then:(dispatch_block_t)then {
#if TARGET_OS_SIMULATOR
    if ([NSUserDefaults.standardUserDefaults boolForKey:kSureKey]) {
        [VIaLog add:@"%@: %@", title, text];
        return then();
    }
#endif
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:text preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { then(); }]];
    [page presentViewController:a animated:YES completion:nil];
}

#if TARGET_OS_SIMULATOR
- (void)useFolderAtPath:(NSString*)path { [self use:[NSURL fileURLWithPath:path isDirectory:YES] unpacked:nil]; }
- (void)pickPaths:(NSArray<NSString*>*)paths from:(UIViewController*)page {
    [self noteCopies:UrlsOf(paths)];
    [self take:UrlsOf(paths) from:page sure:YES];
}
- (void)openPickerFor:(NSString*)what from:(UIViewController*)page {
    if ([what isEqualToString:@"menu"]) return [self addFrom:page done:^(BOOL) {}];
    [self pick:[what isEqualToString:@"folder"] ? VIaPickingFolder : VIaPickingFiles from:page done:^(BOOL) {}];
}
#endif

#pragma mark - put into the app's folder

- (void)lookForDroppedFrom:(UIViewController*)page {
    if (_playing || _done || _lookingForDropped || [VIaArchiveImporter isRunning]) return;
    _lookingForDropped = YES;
    NSString* const documents = [VIaArchiveImporter documentsPath];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        const via::app::Dropped found = via::app::find_dropped(documents.fileSystemRepresentation);
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_lookingForDropped = NO;
            [self dropped:found from:page];
        });
    });
}

- (void)dropped:(const via::app::Dropped&)found from:(UIViewController*)page {
    if (_playing || _done || [VIaArchiveImporter isRunning]) return;
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    if (!found.any()) {
        _dropped = nil;
        if (_folder) return;
        for (const std::string& path : found.stored) {
            NSString* rel = [@"Games" stringByAppendingPathComponent:ns_of(path).lastPathComponent];
            if ([[d stringArrayForKey:kLeftKey] containsObject:rel]) continue;
            [VIaLog add:@"A game lies in the app's folder: %@", rel];
            [self useStored:rel];
            return;
        }
        return;
    }
    NSString* const key = ns_of(found.key);
    if ([key isEqualToString:[d stringForKey:kPassedOverKey]]) return;
    if (![key isEqualToString:_dropped] || page.presentedViewController || !page.view.window) {  // the Files app may still be copying
        _dropped = key;
        __weak UIViewController* weak = page;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 3 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
            if (weak && UIApplication.sharedApplication.applicationState == UIApplicationStateActive) [self lookForDroppedFrom:weak];
        });
        return;
    }
    NSMutableArray<NSString*>*archives = [NSMutableArray new], *items = [NSMutableArray new];
    for (const std::string& p : found.archives) [archives addObject:ns_of(p)];
    for (const std::string& p : found.items) [items addObject:ns_of(p)];
    const NSUInteger count = archives.count + items.count;
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:Say(@"Game files found", @"لقينا ملفات اللعبة")
                         message:[NSString stringWithFormat:@"“%@”%@ (%@) in the app's folder. %@ Wait until the Files app has finished copying.",
                                                            (items.firstObject ?: archives.firstObject).lastPathComponent, count > 1 ? [NSString stringWithFormat:@" and %lu more", (unsigned long)count - 1] : @"",
                                                            [VIaTheme formatBytes:found.bytes], @"The app moves them into the game and unpacks a ZIP or RAR, which needs room for what comes out. An archive inside a folder is deleted once it is unpacked."]
                  preferredStyle:UIAlertControllerStyleAlert];
    dispatch_block_t const use = ^{
        __weak VIaGame* weak = self;
        self->_done = ^(BOOL added) {
            if (added) [weak clearDropped:items archives:archives from:page];
        };
        [self whenFree:page tries:30 then:^{
            if (archives.count) [self importArchives:UrlsOf(archives) with:UrlsOf(items) from:page sure:Sure()];
            else [self addPicked:UrlsOf(items) from:page];
        }];
    };
#if TARGET_OS_SIMULATOR
    if ([d boolForKey:kSureKey]) return use();
#endif
    [a addAction:[UIAlertAction actionWithTitle:Say(@"Use them", @"استخدمها") style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { use(); }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Not now" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [d setObject:key forKey:kPassedOverKey]; }]];
    [page presentViewController:a animated:YES completion:nil];
}

// The files are in the game now. Each one is deleted from where it was put only when the game has it in its full size; an archive is the
// person's to delete.
- (void)clearDropped:(NSArray<NSString*>*)items archives:(NSArray<NSString*>*)archives from:(UIViewController*)page {
    const std::vector<std::string> taken = std::exchange(_taken, {});
    for (NSString* p in items)
        if (std::find(taken.begin(), taken.end(), via::app::std_of(p)) != taken.end()) [NSFileManager.defaultManager removeItemAtPath:p error:nil];
    [self passOverDropped];
    if (!archives.count || !_allUnpacked || !_scan.ready()) return;
    uint64_t bytes = 0;
    for (NSString* p in archives) bytes += [NSFileManager.defaultManager attributesOfItemAtPath:p error:nil].fileSize;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Delete the archive?"
                                                               message:[NSString stringWithFormat:@"“%@”%@ is unpacked, and the game does not need it any more. Deleting it frees %@.", archives.firstObject.lastPathComponent,
                                                                                                  archives.count > 1 ? @" with the others" : @"", [VIaTheme formatBytes:bytes]]
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        for (NSString* p in archives) [NSFileManager.defaultManager removeItemAtPath:p error:nil];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Keep" style:UIAlertActionStyleCancel handler:nil]];
    [self whenFree:page tries:kUntilRead then:^{ [page presentViewController:a animated:YES completion:nil]; }];
}

// What still lies there now is not asked about again.
- (void)passOverDropped {
    NSString* const documents = [VIaArchiveImporter documentsPath];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        NSString* key = ns_of(via::app::find_dropped(documents.fileSystemRepresentation).key);
        dispatch_async(dispatch_get_main_queue(), ^{ [NSUserDefaults.standardUserDefaults setObject:key forKey:kPassedOverKey]; });
    });
}

#pragma mark - removing

- (void)removeFrom:(UIViewController*)page {
    if (!_rel) return [self forgetDeleting:NO from:page];
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Remove this game?"
                         message:[NSString stringWithFormat:@"“%@” is stored inside " VIA_APP_NAME "%@. Delete its files to get the space back, or keep them "
                                                            @"(the Files app shows them under " VIA_APP_NAME ", Games) and only remove the game from this page.",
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
    if (rel) {  // also while it is being deleted, which takes a while
        NSArray* left = [d stringArrayForKey:kLeftKey] ?: @[];
        if (![left containsObject:rel]) [d setObject:[left arrayByAddingObject:rel] forKey:kLeftKey];
    }
    [VIaLog add:@"Game removed%@", deleting ? @", deleting its unpacked files" : @""];
    [self changed];
    if (!deleting || !rel) return;
    [VIaShaders.shared deleteAll];
    [self deleteUnpacked:@[ rel ] from:page];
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
                                                                       message:@"Remove the rest in the Files app: " VIA_APP_NAME ", then Games."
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
                         message:[NSString stringWithFormat:@"“%@” is removed from the app's storage. The archive it came from is not touched.",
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
    NSString* shaders = [VIaShaders.shared folderFor:_scan];
    UIViewController* below = page.parentViewController ?: page;
    if (below.presentedViewController) return [below dismissViewControllerAnimated:YES completion:^{ [self playFrom:page]; }];
    VIaGameViewController* screen = [VIaGameViewController new];
    screen.modalPresentationStyle = UIModalPresentationFullScreen;
    _screen = screen;
    [below presentViewController:screen animated:YES completion:^{
        [VIaLog add:@"Play: starting the engine for %@", package.lastPathComponent];
        self->_playing = YES;
        [screen engineStarting];
        [self changed];
        [VIaEngineBridge launchWithPackageDir:package executable:program shaderDir:shaders metalLayer:(__bridge void*)screen.surface.metalLayer
                                   completion:^(NSString* error) {
            if (error) [VIaLog error:@"Could not start: %@", error];
            else [VIaLog add:@"The engine ended normally"];
            self->_playing = self->_away = NO;
            self->_screen = nil;
            void (^ended)(void) = ^{
                [self changed];
                if (!error) return;
                UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Could not play the game" message:error preferredStyle:UIAlertControllerStyleAlert];
                [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
                [below presentViewController:a animated:YES completion:nil];
            };
            if (screen.presentingViewController) [below dismissViewControllerAnimated:YES completion:ended];
            else ended();
        }];
    }];
}

- (void)goHome {
    if (!_playing || _away || !_screen.presentingViewController) return;
    _away = YES;
    [VIaEngineBridge holdGame:YES];
    [VIaLog add:@"The game stands still: back to the app's pages"];
    [_screen.presentingViewController dismissViewControllerAnimated:YES completion:^{ [self changed]; }];
}

- (void)goBackFrom:(UIViewController*)page {
    UIViewController* below = page.parentViewController ?: page;
    if (!self.paused || !_screen || below.presentedViewController) return;
    [below presentViewController:_screen animated:YES completion:^{
        self->_away = NO;
        [VIaEngineBridge holdGame:NO];
        [self changed];
    }];
}

@end
