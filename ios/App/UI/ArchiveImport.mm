#import "ArchiveImport.h"

#import "Components.h"
#import "DeviceInfo.h"
#import "LogBuffer.h"
#import "Theme.h"

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "ArchiveExtract.h"

// ---- the progress sheet ----------------------------------------------------------------------------------------------------

@interface VIaArchiveSheet : UIViewController
@property(nonatomic, copy, nullable) void (^onCancel)(void);
// fraction < 0: no known total (a spinner-like bar that does not move)
- (void)showTitle:(NSString*)title subtitle:(NSString*)subtitle detail:(NSString*)detail fraction:(float)fraction;
@end

@implementation VIaArchiveSheet {
    UILabel* _title;
    UILabel* _subtitle;
    UILabel* _detail;
    UIProgressView* _bar;
    VIaButton* _cancel;
    NSString* _pendingTitle, *_pendingSub, *_pendingDetail;
    float _pendingFraction;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithWhite:0 alpha:0.66];
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Game archive" symbol:@"archivebox.fill"];
    card.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:card];

    _title = [UILabel new];
    _title.font = [VIaTheme font:20 weight:UIFontWeightHeavy];
    _title.textColor = VIaTheme.textPrimary;
    _title.numberOfLines = 2;
    _subtitle = [UILabel new];
    _subtitle.font = [VIaTheme font:13 weight:UIFontWeightMedium];
    _subtitle.textColor = VIaTheme.textSecondary;
    _subtitle.numberOfLines = 2;
    _subtitle.lineBreakMode = NSLineBreakByTruncatingMiddle;
    _bar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    _bar.progressTintColor = VIaTheme.accentB;
    _bar.trackTintColor = [VIaTheme hex:0xFFFFFF alpha:0.12];
    _detail = [UILabel new];
    _detail.font = [VIaTheme mono:12];
    _detail.textColor = VIaTheme.textSecondary;
    _detail.numberOfLines = 3;
    _cancel = [VIaButton buttonWithTitle:@"Cancel" symbol:@"xmark" style:VIaButtonStyleDestructive];
    [_cancel addTarget:self action:@selector(cancelTapped) forControlEvents:UIControlEventTouchUpInside];

    [card.stack addArrangedSubview:_title];
    [card.stack addArrangedSubview:_subtitle];
    [card.stack addArrangedSubview:_bar];
    [card.stack addArrangedSubview:_detail];
    [card.stack addArrangedSubview:[VIaRows caption:@"Keep " VIA_APP_NAME " open until this finishes. If it is interrupted, import the same archive again: it continues where it stopped. The archive itself is not changed."]];
    [card.stack addArrangedSubview:_cancel];

    [NSLayoutConstraint activateConstraints:@[
        [card.centerYAnchor constraintEqualToAnchor:self.view.centerYAnchor],
        [card.leadingAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.leadingAnchor constant:20],
        [card.trailingAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.trailingAnchor constant:-20],
    ]];
    if (_pendingTitle) [self showTitle:_pendingTitle subtitle:_pendingSub detail:_pendingDetail fraction:_pendingFraction];
}

- (void)showTitle:(NSString*)title subtitle:(NSString*)subtitle detail:(NSString*)detail fraction:(float)fraction {
    if (!self.isViewLoaded) {  // asked before the sheet is on screen: shown as soon as it is
        _pendingTitle = title;
        _pendingSub = subtitle;
        _pendingDetail = detail;
        _pendingFraction = fraction;
        return;
    }
    _title.text = title;
    _subtitle.text = subtitle;
    _detail.text = detail;
    _bar.progress = fraction < 0 ? 0 : MIN(fraction, 1.f);
    _bar.alpha = fraction < 0 ? 0.35 : 1;
}

- (void)cancelTapped {
    _cancel.enabled = NO;
    if (self.onCancel) self.onCancel();
}

@end

// ---- the flow --------------------------------------------------------------------------------------------------------------

namespace {

NSString* Str(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

int g_running = 0;  // imports on screen; main thread only

uint64_t FreeBytes(NSString* path) {
    NSURL* u = [NSURL fileURLWithPath:path];
    NSNumber* important = nil;
    [u getResourceValue:&important forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
    if (important) return important.unsignedLongLongValue;
    NSNumber* plain = nil;
    NSError* error = nil;
    if (![u getResourceValue:&plain forKey:NSURLVolumeAvailableCapacityKey error:&error])
        [VIaLog warn:@"iOS did not say how much space is free: %@", error.localizedDescription];
    return plain.unsignedLongLongValue;
}

}  // namespace

@implementation VIaArchiveImporter {
    __weak UIViewController* _presenter;
    NSArray<NSURL*>* _urls;
    NSMutableArray<NSURL*>* _scoped;
    std::vector<std::string> _volumes;
    NSString* _existingRel;
    NSString* _resumeRel;  // the folder an earlier unpack of this same archive did not finish, or nil
    BOOL _autoConfirm;
    BOOL _merge;
    BOOL _inPart;  // the person knows that it is not a whole game
    BOOL _replace;
    via::app::ArchiveOptions _options;
    std::shared_ptr<via::app::ArchiveScan> _scan;
    std::shared_ptr<std::atomic<bool>> _cancel;
    VIaArchiveSheet* _sheet;
    BOOL _sheetUp;                    // the sheet has finished sliding in (UIKit ignores a dismissal asked for while it still is)
    void (^_afterSheetUp)(void);      // what to do the moment it has
    void (^_completion)(NSString* _Nullable);
    VIaArchiveImporter* _keepAlive;
    UIBackgroundTaskIdentifier _bg;
    BOOL _finished;
}

#pragma mark - folders

+ (NSString*)documentsPath {
    return NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject ?: NSTemporaryDirectory();
}

+ (NSString*)gamesRootPath {
    NSString* root = [[self documentsPath] stringByAppendingPathComponent:@"Games"];
    NSFileManager* fm = NSFileManager.defaultManager;
    NSError* error = nil;
    if (![fm fileExistsAtPath:root] && ![fm createDirectoryAtPath:root withIntermediateDirectories:YES attributes:nil error:&error])
        [VIaLog error:@"The Games folder could not be made: %@", error.localizedDescription];
    // tens of GB of game files do not belong in an iCloud or computer backup
    if (![[NSURL fileURLWithPath:root] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:&error])
        [VIaLog warn:@"The Games folder stays in the phone's backups: %@", error.localizedDescription];
    return root;
}

+ (NSString*)absolutePathForRelative:(NSString*)rel {
    if (!rel.length || [rel hasPrefix:@"/"]) return @"";
    for (NSString* part in [rel pathComponents])
        if ([part isEqualToString:@".."]) return @"";
    return [[self documentsPath] stringByAppendingPathComponent:rel];
}

+ (BOOL)isRunning {
    return g_running > 0;
}

+ (BOOL)deleteGameAtRelative:(NSString*)rel {
    NSString* abs = [self absolutePathForRelative:rel];
    NSString* root = [[self documentsPath] stringByAppendingPathComponent:@"Games"];
    // Only folders inside Documents/Games are ever removed, never Games itself, never anything outside it.
    if (!abs.length || ![abs hasPrefix:[root stringByAppendingString:@"/"]] || abs.length <= root.length + 1) return NO;
    NSFileManager* fm = NSFileManager.defaultManager;
    if (![fm fileExistsAtPath:abs]) return YES;
    NSError* err = nil;
    const BOOL ok = [fm removeItemAtPath:abs error:&err];
    if (ok) [VIaLog add:@"deleted unpacked game %@", rel];
    else [VIaLog error:@"the unpacked game %@ could not be deleted: %@", rel, err.localizedDescription ?: @"no reason given"];
    return ok;
}

+ (uint64_t)bytesUnderPath:(NSString*)path {
    uint64_t total = 0;
    NSDirectoryEnumerator* en = [NSFileManager.defaultManager enumeratorAtURL:[NSURL fileURLWithPath:path]
                                                   includingPropertiesForKeys:@[ NSURLFileSizeKey, NSURLIsRegularFileKey ]
                                                                      options:0
                                                                 errorHandler:^BOOL(NSURL*, NSError*) { return YES; }];
    for (NSURL* u in en) {
        NSNumber* regular = nil;
        NSNumber* size = nil;
        [u getResourceValue:&regular forKey:NSURLIsRegularFileKey error:nil];
        if (!regular.boolValue) continue;
        [u getResourceValue:&size forKey:NSURLFileSizeKey error:nil];
        total += size.unsignedLongLongValue;
    }
    return total;
}

+ (NSString*)uniqueFolderNamed:(NSString*)base {
    NSString* root = [self gamesRootPath];
    NSFileManager* fm = NSFileManager.defaultManager;
    NSString* name = base;
    for (int i = 2; [fm fileExistsAtPath:[root stringByAppendingPathComponent:name]]; ++i)
        name = [NSString stringWithFormat:@"%@ %d", base, i];
    return name;
}

#pragma mark - entry point

+ (void)importURLs:(NSArray<NSURL*>*)urls
              from:(UIViewController*)presenter
       existingRel:(NSString*)existingRel
             merge:(BOOL)merge
       autoConfirm:(BOOL)autoConfirm
        completion:(void (^)(NSString*))completion {
    VIaArchiveImporter* imp = [VIaArchiveImporter new];
    imp->_presenter = presenter;
    imp->_urls = [urls copy];
    imp->_existingRel = existingRel.length ? [existingRel copy] : nil;
    imp->_autoConfirm = autoConfirm;
    imp->_merge = merge && imp->_existingRel;
    imp->_completion = [completion copy];
    imp->_keepAlive = imp;  // alive until finish
    imp->_bg = UIBackgroundTaskInvalid;
    ++g_running;
    [imp begin];
}

- (void)begin {
    _cancel = std::make_shared<std::atomic<bool>>(false);
    _scoped = [NSMutableArray array];
    std::vector<std::string> picked;
    for (NSURL* u in _urls) {
        if ([u startAccessingSecurityScopedResource]) [_scoped addObject:u];
        if (const char* p = u.fileSystemRepresentation) picked.push_back(p);
    }
    std::string detail;
    if (!via::app::archive_library_ready(&detail)) {
        [self failTitle:@"Archives are not available" message:Str(detail)];
        return;
    }
    const via::app::VolumeSet vs = via::app::order_archive_volumes(picked);
    if (!vs.error.empty()) {
        [self failTitle:@"Cannot use these files" message:Str(vs.error)];
        return;
    }
    _volumes = vs.paths;
    [VIaLog add:@"archive import: %@ with %zu file%@ (%@)", Str(via::app::archive_kind_name(vs.kind)), vs.paths.size(),
                vs.paths.size() == 1 ? @"" : @"s", Str(detail)];
    if (!_merge && _existingRel.length && [NSFileManager.defaultManager fileExistsAtPath:[VIaArchiveImporter absolutePathForRelative:_existingRel]])
        [self askAddOrReplace];
    else
        [self startScan];
}

#pragma mark - steps

- (UIViewController*)alertHost {
    UIViewController* top = _sheet ?: _presenter;
    while (top.presentedViewController) top = top.presentedViewController;
    return top;
}

- (void)askAddOrReplace {
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"A game is already unpacked"
                         message:@"Add the files of this archive to it (for example the translated shaders for the game), or replace the game with this archive? "
                                 @"Replacing deletes the old unpacked files after the new ones are in place, so it needs room for both."
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Add to current game" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        self->_merge = YES;
        [self startScan];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Replace current game" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        self->_replace = YES;
        [self startScan];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self finishWithRel:nil]; }]];
    [[self alertHost] presentViewController:a animated:YES completion:nil];
}

- (void)presentSheet {
    if (_sheet) return;
    _sheet = [VIaArchiveSheet new];
    _sheet.modalPresentationStyle = UIModalPresentationOverFullScreen;
    _sheet.modalTransitionStyle = UIModalTransitionStyleCrossDissolve;
    _sheet.modalInPresentation = YES;
    __weak VIaArchiveImporter* weak = self;
    _sheet.onCancel = ^{
        VIaArchiveImporter* me = weak;
        if (!me) return;
        *me->_cancel = true;
        const BOOL kept = me->_merge || me->_resumeRel;  // a folder that was there before stays
        [me->_sheet showTitle:@"Cancelling" subtitle:@""
                       detail:kept ? @"Stopping. What is unpacked already stays." : @"Stopping and removing what was unpacked so far" fraction:-1];
    };
    [_presenter presentViewController:_sheet animated:YES completion:^{
        self->_sheetUp = YES;
        void (^later)(void) = self->_afterSheetUp;
        self->_afterSheetUp = nil;
        if (later) later();
    }];
    [VIaDeviceInfo keepAwake:YES for:@"unpacking"];  // the lock screen stops the app
    if (_bg == UIBackgroundTaskInvalid) {
        _bg = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"Unpacking game archive" expirationHandler:^{
            if (self->_bg != UIBackgroundTaskInvalid) [UIApplication.sharedApplication endBackgroundTask:self->_bg];
            self->_bg = UIBackgroundTaskInvalid;
        }];
    }
}

- (NSString*)archiveName {
    return Str(_volumes.empty() ? std::string() : std::string(_volumes.front()).substr(_volumes.front().find_last_of('/') + 1));
}

- (void)startScan {
    _options = via::app::ArchiveOptions();
    _options.free_bytes = FreeBytes([VIaArchiveImporter documentsPath]);
    _options.require_shaders_rpf = !_merge && !_inPart;
    const std::string resume = via::app::unfinished_unpack_of([VIaArchiveImporter gamesRootPath].fileSystemRepresentation, _volumes);
    if (!resume.empty()) {
        NSString* rel = [@"Games" stringByAppendingPathComponent:Str(resume).lastPathComponent];
        // Adding to the current game goes into that game's folder, wherever the archive was being unpacked before.
        if (!_merge || [rel isEqualToString:_existingRel]) {
            _options.resume_dir = resume;
            _resumeRel = rel;
            [VIaLog warn:@"an earlier unpack of this archive did not finish: continuing in %@", rel];
        }
    }
    [self presentSheet];
    [_sheet showTitle:@"Checking the archive" subtitle:[self archiveName] detail:@"Reading the file list" fraction:-1];

    const std::vector<std::string> vols = _volumes;
    const via::app::ArchiveOptions opt = _options;
    const auto cancel = _cancel;
    __weak VIaArchiveImporter* weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        double last = 0;
        via::app::ProgressFn pf = [&](const via::app::Progress& p) {
            if (cancel->load()) return false;
            const double now = CACurrentMediaTime();
            if (now - last >= 0.15) {
                last = now;
                const uint64_t n = p.files_done;
                __weak VIaArchiveImporter* importer = weak;  // copies: this runs after the scan is over and its variables are gone
                const auto stop = cancel;
                dispatch_async(dispatch_get_main_queue(), ^{
                    VIaArchiveImporter* me = importer;
                    if (me && !me->_finished && !stop->load())
                        [me->_sheet showTitle:@"Checking the archive" subtitle:[me archiveName]
                                       detail:[NSString stringWithFormat:@"%llu entries read", n] fraction:-1];
                });
            }
            return true;
        };
        auto scan = std::make_shared<via::app::ArchiveScan>(via::app::scan_archive(vols, opt, pf));
        dispatch_async(dispatch_get_main_queue(), ^{ [weak scanFinished:scan]; });
    });
}

- (void)scanFinished:(std::shared_ptr<via::app::ArchiveScan>)scan {
    if (_finished) return;
    _scan = scan;
    if (scan->cancelled) {
        [VIaLog add:@"archive import cancelled while checking"];
        [self finishWithRel:nil];
        return;
    }
    // Packed twice: the game comes out in the next step (VIaGame, unpackInnerFrom:). A game that is there is not deleted for that.
    if (scan->not_a_game && scan->has_archives && !_replace) {
        _inPart = YES;
        [self startScan];
        return;
    }
    if (scan->not_a_game) {
        [self notAGame:Str(scan->error) files:scan->has_game_files];
        return;
    }
    if (!scan->ok) {
        NSString* msg = Str(scan->error);
        if (_replace && [msg hasPrefix:@"Not enough free space"])
            msg = [msg stringByAppendingString:@" To replace the game, delete the current one first (Forget, then Delete files) and import again."];
        [self failTitle:@"Cannot unpack this archive" message:msg];
        return;
    }
    NSMutableString* text = [NSMutableString string];
    [text appendFormat:@"%@ (%@)\n", [self archiveName], Str(via::app::archive_kind_name(scan->kind))];
    [text appendFormat:@"%llu files, %@ once unpacked.", scan->files, [VIaTheme formatBytes:scan->unpacked_bytes]];
    if (scan->kept_files) [text appendFormat:@" %@ of it is there from last time, so only the rest is unpacked.", [VIaTheme formatBytes:scan->kept_bytes]];
    if (_options.free_bytes) [text appendFormat:@" About %@ is free on this phone.", [VIaTheme formatBytes:_options.free_bytes]];
    [text appendString:@"\n"];
    for (const auto& n : scan->notes) [text appendFormat:@"%@.\n", Str(n)];
    [text appendString:@"\nThe files are copied into the storage of " VIA_APP_NAME " (the Files app shows them under " VIA_APP_NAME ", Games). "
                       @"The archive itself is not changed or deleted."];
    if (_autoConfirm) {
        [self startUnpack];
        return;
    }
    UIAlertController* a = [UIAlertController alertControllerWithTitle:_resumeRel ? @"Continue unpacking?" : _merge ? @"Add this archive to the game?" : @"Unpack this archive?"
                                                               message:text
                                                        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:_resumeRel ? @"Continue" : _merge ? @"Add" : @"Unpack" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [self startUnpack]; }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self finishWithRel:nil]; }]];
    [[self alertHost] presentViewController:a animated:YES completion:nil];
}

// Files that belong to a game: into the one unpacked here, which the person may have meant to begin with.
- (void)notAGame:(NSString*)what files:(BOOL)files {
    NSString* const title = @"This archive is not a whole game";
    const BOOL game = _existingRel.length && [NSFileManager.defaultManager fileExistsAtPath:[VIaArchiveImporter absolutePathForRelative:_existingRel]];
    if (!game && !files) {
        [self failTitle:title message:[what stringByAppendingString:@"\n\nIf it belongs to a game you keep in a folder, unpack it in the Files app and put what comes out into that folder. "
                                                                    @"Then press Check in Settings, Game files."]];
        return;
    }
    [VIaLog warn:@"%@: %@", title, what];
    UIAlertController* a = [UIAlertController alertControllerWithTitle:title
                                                               message:game ? [what stringByAppendingFormat:@"\n\nAdd its files to “%@”?", _existingRel.lastPathComponent]
                                                                            : [what stringByAppendingString:@"\n\nYou can unpack it all the same and add the other files later."]
                                                        preferredStyle:UIAlertControllerStyleAlert];
    if (!game) [a addAction:[UIAlertAction actionWithTitle:@"Unpack anyway" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        self->_inPart = YES;
        [self startScan];
    }]];
    else [a addAction:[UIAlertAction actionWithTitle:@"Add to this game" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        self->_merge = YES;
        self->_replace = NO;
        self->_resumeRel = nil;
        [self startScan];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { [self finishWithRel:nil]; }]];
    [[self alertHost] presentViewController:a animated:YES completion:nil];
}

- (void)startUnpack {
    NSString* rel = nil;
    if (_merge) {
        rel = _existingRel;
    } else if (_resumeRel) {
        rel = _resumeRel;
    } else {
        NSString* base = Str(via::app::suggest_folder_name(_volumes));
        rel = [@"Games" stringByAppendingPathComponent:[VIaArchiveImporter uniqueFolderNamed:base]];
    }
    NSString* dest = [VIaArchiveImporter absolutePathForRelative:rel];
    [VIaArchiveImporter gamesRootPath];  // makes sure Games exists with the backup exclusion
    [VIaLog add:@"unpacking into %@", rel];
    [_sheet showTitle:@"Unpacking the game" subtitle:[self archiveName] detail:@"Starting" fraction:0];

    const std::vector<std::string> vols = _volumes;
    const via::app::ArchiveOptions opt = _options;
    const auto scan = _scan;
    const auto cancel = _cancel;
    const std::string destPath = dest.fileSystemRepresentation;
    __weak VIaArchiveImporter* weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        double last = 0;
        via::app::ProgressFn pf = [&](const via::app::Progress& p) {
            if (cancel->load()) return false;
            const double now = CACurrentMediaTime();
            if (now - last >= 0.12) {
                last = now;
                const uint64_t done = p.files_done, total = p.files_total, bytes = p.bytes_done, btotal = p.bytes_total;
                NSString* current = p.current ? Str(*p.current) : @"";
                __weak VIaArchiveImporter* importer = weak;  // copies, as above: a block in a lambda takes [&] variables by reference
                const auto stop = cancel;
                dispatch_async(dispatch_get_main_queue(), ^{
                    VIaArchiveImporter* me = importer;
                    if (!me || me->_finished || stop->load()) return;
                    const float frac = btotal ? static_cast<float>(static_cast<double>(bytes) / static_cast<double>(btotal)) : -1.f;
                    [me->_sheet showTitle:@"Unpacking the game" subtitle:[me archiveName]
                                   detail:[NSString stringWithFormat:@"%llu of %llu files  ·  %@ of %@\n%@", done, total, [VIaTheme formatBytes:bytes],
                                                                     [VIaTheme formatBytes:btotal], current]
                                 fraction:frac];
                });
            }
            return true;
        };
        const via::app::ExtractResult res = via::app::extract_archive(vols, destPath, opt, scan.get(), pf);
        dispatch_async(dispatch_get_main_queue(), ^{ [weak unpackFinished:res rel:rel]; });
    });
}

- (void)unpackFinished:(via::app::ExtractResult)res rel:(NSString*)rel {
    if (_finished) return;
    if (res.cancelled) {
        [VIaLog add:@"archive import cancelled%@", _merge || _resumeRel ? @"; what was unpacked stays" : @"; partial files removed"];
        [self finishWithRel:nil];
        return;
    }
    if (!res.ok) {
        [self failTitle:@"The archive could not be unpacked" message:Str(res.error)];
        return;
    }
    [VIaLog add:@"unpacked %llu files, %@, into %@ (%llu files were there from last time)", res.files_written, [VIaTheme formatBytes:res.bytes_written], rel, res.files_kept];
    if (_replace && _existingRel.length && ![_existingRel isEqualToString:rel]) {
        // The new game is complete: the old one can go. Tens of GB take a while to remove, so not on the main thread; the user
        // is already looking at the new game (and the old folder is gone for the app either way).
        NSString* old = [_existingRel copy];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ [VIaArchiveImporter deleteGameAtRelative:old]; });
    }
    [self finishWithRel:rel];
}

#pragma mark - end

- (void)failTitle:(NSString*)title message:(NSString*)message {
    [VIaLog error:@"%@: %@", title, message];
    UIViewController* host = _presenter;
    void (^show)(void) = ^{
        UIAlertController* a = [UIAlertController alertControllerWithTitle:title message:message preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        UIViewController* top = host;
        while (top.presentedViewController) top = top.presentedViewController;
        [top presentViewController:a animated:YES completion:nil];
    };
    [self finishWithRel:nil after:show];
}

- (void)finishWithRel:(NSString*)rel {
    [self finishWithRel:rel after:nil];
}

- (void)finishWithRel:(NSString*)rel after:(void (^)(void))after {
    if (_finished) return;
    _finished = YES;
    --g_running;
    for (NSURL* u in _scoped) [u stopAccessingSecurityScopedResource];
    _scoped = nil;
    [VIaDeviceInfo keepAwake:NO for:@"unpacking"];
    if (_bg != UIBackgroundTaskInvalid) {
        [UIApplication.sharedApplication endBackgroundTask:_bg];
        _bg = UIBackgroundTaskInvalid;
    }
    void (^completion)(NSString*) = _completion;
    _completion = nil;
    VIaArchiveSheet* sheet = _sheet;
    _sheet = nil;
    void (^done)(void) = ^{
        if (after) after();
        if (completion) completion(rel);
        self->_keepAlive = nil;
    };
    if (!sheet) {
        done();
    } else if (!_sheetUp) {
        // A refusal can come within milliseconds (a wrong file): the sheet is still sliding in, and UIKit ignores a dismissal asked
        // for during that, which would leave it on screen for good. Take it down the moment it is up.
        _afterSheetUp = ^{ [sheet.presentingViewController dismissViewControllerAnimated:YES completion:done]; };
        // If it never comes up (the presenting screen was not on display), do not hang: finish anyway.
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(3 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
            if (!self->_afterSheetUp) return;  // it came up and was taken down already
            self->_afterSheetUp = nil;
            if (sheet.presentingViewController) [sheet dismissViewControllerAnimated:NO completion:nil];
            done();
        });
    } else {
        [sheet.presentingViewController dismissViewControllerAnimated:YES completion:done];
    }
}

@end
