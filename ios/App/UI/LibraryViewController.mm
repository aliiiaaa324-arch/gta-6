#import "LibraryViewController.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "ArchiveImport.h"
#import "CodeDesk.h"
#import "Components.h"
#import "DeveloperMode.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "JitBridge.h"
#import "GameFolder.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "Settings.h"
#import "Theme.h"

#include <string>

#include "ArchiveExtract.h"

static NSString* const kBookmarkKey = @"via.gameFolderBookmark";
// The game unpacked from an archive, as a path relative to Documents. The container's absolute path changes when the app is
// reinstalled or signed again, so an absolute path (or a bookmark of it) would go stale; the relative one does not.
static NSString* const kExtractedKey = @"via.extractedGameRel";
// A folder unpacked from an archive can hold the package deeper than a folder the user picked by hand (Release/Game/...).
static const int kExtractedScanDepth = 4;

@implementation VIaLibraryViewController {
    NSURL* _folderURL;  // security-scoped; access stays open while the engine may read it
    via::app::Scan _scan;
    BOOL _haveScan;
    NSInteger _source;  // 0 Xbox package, 1 PC files
    NSString* _extractedRel;  // Documents-relative folder of the game unpacked from an archive; nil for a folder picked in Files
    BOOL _incomplete;         // the unpack marker is still in the folder: an unpack into it did not finish
    uint64_t _storedBytes;    // size of the unpacked game, counted in the background
    BOOL _storedKnown;
    __weak UIDocumentPickerViewController* _archivePicker;  // the picker on screen, when it is the archive one
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [self restoreBookmark];
    [self rebuild];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(rebuild)
                                               name:UIApplicationDidBecomeActiveNotification object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self rebuild];
}

#pragma mark - content

- (UIView*)chipsRow {
    const BOOL linked = [VIaEngineBridge state] == VIaEngineStateLinked;
    const BOOL jit = [VIaEngineBridge jitAvailable];
    const uint64_t free = [VIaDeviceInfo freeDiskBytes];
    NSMutableArray* chips = [NSMutableArray new];
    if ([VIaDeveloperMode isDeveloperBuild]) [chips addObject:[VIaChipView chip:@"Developer build" symbol:@"hammer" status:VIaStatusInfo]];
    [chips addObjectsFromArray:@[
        [VIaChipView chip:linked ? @"Engine linked" : @"Engine not linked" symbol:@"cpu"
                   status:linked ? VIaStatusOK : VIaStatusWarn],
        [VIaChipView chip:jit ? @"JIT on" : @"JIT off" symbol:@"bolt.fill" status:jit ? VIaStatusOK : VIaStatusWarn],
        [VIaChipView chip:[NSString stringWithFormat:@"%.0f GB RAM", [VIaDeviceInfo physicalMemory] / 1e9]
                   symbol:@"memorychip" status:VIaStatusInfo],
        [VIaChipView chip:[NSString stringWithFormat:@"%@ free", [VIaTheme formatBytes:free]] symbol:@"internaldrive"
                   status:free >= via::app::kLowFreeBytes ? VIaStatusOK : VIaStatusWarn],
    ]];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:chips];
    row.spacing = 8;
    row.translatesAutoresizingMaskIntoConstraints = NO;
    UIScrollView* s = [UIScrollView new];
    s.showsHorizontalScrollIndicator = NO;
    s.clipsToBounds = NO;
    [s addSubview:row];
    [NSLayoutConstraint activateConstraints:@[
        [row.topAnchor constraintEqualToAnchor:s.contentLayoutGuide.topAnchor],
        [row.bottomAnchor constraintEqualToAnchor:s.contentLayoutGuide.bottomAnchor],
        [row.leadingAnchor constraintEqualToAnchor:s.contentLayoutGuide.leadingAnchor],
        [row.trailingAnchor constraintEqualToAnchor:s.contentLayoutGuide.trailingAnchor],
        [row.heightAnchor constraintEqualToAnchor:s.frameLayoutGuide.heightAnchor],
        [s.heightAnchor constraintEqualToConstant:30],
    ]];
    return s;
}

- (UIView*)banner {
    const BOOL ready = _haveScan && _scan.ready() && !_incomplete;
    UIView* b = [UIView new];
    b.layer.cornerRadius = 16;
    b.layer.cornerCurve = kCACornerCurveContinuous;
    b.clipsToBounds = YES;
    CAGradientLayer* g = [CAGradientLayer layer];
    g.colors = ready ? @[ (id)[VIaTheme hex:0x1E3A5F alpha:1].CGColor, (id)[VIaTheme hex:0x3B2A7A alpha:1].CGColor ]
                     : @[ (id)[VIaTheme hex:0x1B2030 alpha:1].CGColor, (id)[VIaTheme hex:0x242B40 alpha:1].CGColor ];
    g.startPoint = CGPointMake(0, 0);
    g.endPoint = CGPointMake(1, 1);
    g.frame = CGRectMake(0, 0, 4000, 4000);
    [b.layer insertSublayer:g atIndex:0];
    UIImageView* icon = [[UIImageView alloc]
        initWithImage:[UIImage systemImageNamed:ready ? @"shippingbox.fill" : @"folder.badge.plus"
                              withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:34
                                                                                               weight:UIImageSymbolWeightSemibold]]];
    icon.tintColor = [UIColor colorWithWhite:1 alpha:0.9];
    UILabel* t = [UILabel new];
    t.numberOfLines = 2;
    t.font = [VIaTheme font:20 weight:UIFontWeightHeavy];
    t.textColor = UIColor.whiteColor;
    t.text = _folderURL ? (ready ? _folderURL.lastPathComponent : @"Folder needs attention") : @"No game imported";
    UILabel* s = [UILabel new];
    s.font = [VIaTheme font:13 weight:UIFontWeightMedium];
    s.textColor = [UIColor colorWithWhite:1 alpha:0.7];
    s.numberOfLines = 2;
    if (_incomplete)
        s.text = @"Unpacking did not finish";
    else if (ready)
        s.text = [NSString stringWithFormat:@"Xbox package  ·  %zu executable%@%@", _scan.executables.size(),
                                            _scan.executables.size() == 1 ? @"" : @"s", _extractedRel ? @"  ·  stored in the app" : @""];
    else
        s.text = @"Pick the folder that directly contains shaders.rpf, or import a ZIP or RAR";
    UIStackView* texts = [[UIStackView alloc] initWithArrangedSubviews:@[ t, s ]];
    texts.axis = UILayoutConstraintAxisVertical;
    texts.spacing = 3;
    UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ icon, texts ]];
    h.spacing = 16;
    h.alignment = UIStackViewAlignmentCenter;
    h.translatesAutoresizingMaskIntoConstraints = NO;
    [b addSubview:h];
    [NSLayoutConstraint activateConstraints:@[
        [h.leadingAnchor constraintEqualToAnchor:b.leadingAnchor constant:18],
        [h.trailingAnchor constraintEqualToAnchor:b.trailingAnchor constant:-18],
        [h.topAnchor constraintEqualToAnchor:b.topAnchor constant:20],
        [h.bottomAnchor constraintEqualToAnchor:b.bottomAnchor constant:-20],
    ]];
    return b;
}

- (void)rebuild {
    [self resetContentWithTitle:@"GTA VI Port" subtitle:@"Local runner  ·  ARM64  ·  Metal" logo:YES];
    UIStackView* c = self.content;
    [c addArrangedSubview:[self chipsRow]];

    UISegmentedControl* seg = [[UISegmentedControl alloc] initWithItems:@[ @"Xbox package", @"PC files" ]];
    seg.selectedSegmentIndex = _source;
    seg.selectedSegmentTintColor = VIaTheme.accentA;
    [seg setTitleTextAttributes:@{NSForegroundColorAttributeName : UIColor.whiteColor,
                                  NSFontAttributeName : [VIaTheme font:14 weight:UIFontWeightSemibold]}
                       forState:UIControlStateNormal];
    [seg addTarget:self action:@selector(sourceChanged:) forControlEvents:UIControlEventValueChanged];
    [c addArrangedSubview:seg];

    // ---- game card
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Game" symbol:@"opticaldisc.fill"];
    if (_source == 1) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad text:@"PC files are not supported yet"
                                                detail:@"The engine reads the Xbox package layout only. Switch to “Xbox package”."]];
    } else {
        [card.stack addArrangedSubview:[self banner]];
        if (_folderURL && _haveScan) {
            const via::app::Scan& s = _scan;
            if (s.layout == via::app::Layout::XboxPackage) {
                [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK text:@"Xbox package found"
                                                        detail:[NSString stringWithUTF8String:s.package_dir.c_str()]]];
                [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK
                                                          text:[NSString stringWithFormat:@"shaders.rpf  ·  %.2f GiB", s.shaders_rpf_bytes / double(1ull << 30)]
                                                        detail:nil]];
                for (const auto& e : s.executables)
                    [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK text:@"Executable"
                                                            detail:[[NSString stringWithUTF8String:e.c_str()] lastPathComponent]]];
                if (!s.shader_dir.empty()) {
                    NSString* dir = [NSString stringWithUTF8String:s.shader_dir.c_str()] ?: @"";
                    NSString* base = _folderURL.path ?: @"";
                    NSString* shown = [dir hasPrefix:base] && dir.length > base.length ? [dir substringFromIndex:base.length + 1] : dir.lastPathComponent;
                    [card.stack addArrangedSubview:[VIaRows status:s.shader_native_hashes ? VIaStatusOK : VIaStatusWarn
                                                              text:@"Translated shaders found"
                                                            detail:s.shader_native_hashes ? shown
                                                                                          : [shown stringByAppendingString:@"  ·  native_hashes.txt is missing beside index.json (the shader tool writes it), so the native pipeline states are off"]]];
                    [card.stack addArrangedSubview:s.metal_texts
                        ? [VIaRows status:VIaStatusOK text:@"Metal shaders found" detail:@"This phone's GPU compiles each one the first time the game uses it, so a first run is slow."]
                        : [VIaRows status:VIaStatusBad text:@"Metal shaders missing" detail:@"The engine falls back to Vulkan, which does not draw the game's world. Run tools/ios/build_shader_corpus.py again and copy the whole apple folder (metal, spirv, dxbc, bcpack)."]];
                    if (!s.texture_profile)
                        [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn text:@"Texture profile missing" detail:@"Without apple/bcpack/history.bcph many textures cannot be unpacked. The shader tool writes it (step textures)."]];
                } else {
                    [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn text:@"Translated shaders not found"
                                                            detail:@"Make them once on a computer from your package: tools/mac/GTA-VI-Port-Mac.command on a Mac, or tools/ios/build_shader_corpus.py anywhere. Copy the whole apple folder it writes into this game folder. Play starts the engine anyway, but no pipeline that needs a shader can be built without them."]];
                }
            }
            for (const auto& p : s.problems)
                [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad text:[NSString stringWithUTF8String:p.c_str()] detail:nil]];
            if (_extractedRel) {
                if (_incomplete)
                    [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad text:@"Unpacking did not finish"
                                                            detail:@"The app was closed, or the phone ran out of space, while an archive was being unpacked into this game. Import the archive again (Add to current game) and it continues where it stopped, or remove the game and start over."]];
                [card.stack addArrangedSubview:[VIaRows key:@"Stored in the app" value:_storedKnown ? [VIaTheme formatBytes:_storedBytes] : @"counting"]];
            }
            const uint64_t free = [VIaDeviceInfo freeDiskBytes];
            [card.stack addArrangedSubview:[VIaRows status:free >= via::app::kLowFreeBytes ? VIaStatusOK : VIaStatusWarn
                                                      text:[NSString stringWithFormat:@"%@ free on this phone", [VIaTheme formatBytes:free]]
                                                    detail:@"A run writes its caches, the saves and the log into the app. The game's files are only read."]];
        } else {
            [card.stack addArrangedSubview:[VIaRows caption:@"A folder you pick stays where it is: the app reads it in place from the Files app and never copies or changes it. A ZIP or RAR you import is unpacked into this app's own storage (the Files app shows it under GTA VI Port); the archive itself is not changed."]];
        }
        NSArray<NSDictionary<NSString*, NSString*>*>* unfinished = [self unfinishedUnpacks];
        for (NSDictionary<NSString*, NSString*>* u in unfinished)
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn
                                                      text:[NSString stringWithFormat:@"“%@” is not unpacked completely", u[@"folder"]]
                                                    detail:u[@"archive"].length
                                                        ? [NSString stringWithFormat:@"The app was closed in the middle of it. Import “%@” again (with all its parts) and it continues where it stopped, or delete what is there to get the space back.", u[@"archive"]]
                                                        : @"The app was closed in the middle of it. Import the archive again, or delete what is there to get the space back."]];
        if (unfinished.count) {
            VIaGradientButton* del = [VIaGradientButton buttonWithTitle:@"Delete unfinished files" symbol:@"trash" style:VIaButtonStyleDestructive];
            [del addTarget:self action:@selector(deleteUnfinishedTapped) forControlEvents:UIControlEventTouchUpInside];
            [card.stack addArrangedSubview:del];
        }
        VIaGradientButton* arc = [VIaGradientButton buttonWithTitle:@"Import ZIP or RAR" symbol:@"archivebox" style:VIaButtonStyleSecondary];
        [arc addTarget:self action:@selector(importArchiveTapped) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:arc];
        VIaGradientButton* imp = [VIaGradientButton buttonWithTitle:_folderURL ? (_extractedRel ? @"Use another folder" : @"Change folder")
                                                                               : @"Import game folder"
                                                             symbol:@"folder.badge.plus" style:VIaButtonStyleSecondary];
        [imp addTarget:self action:@selector(importTapped) forControlEvents:UIControlEventTouchUpInside];
        NSMutableArray* buttons = [NSMutableArray arrayWithObject:imp];
        if (_folderURL) {
            VIaGradientButton* forget = [VIaGradientButton buttonWithTitle:@"Forget" symbol:@"trash" style:VIaButtonStyleDestructive];
            [forget addTarget:self action:@selector(forgetTapped) forControlEvents:UIControlEventTouchUpInside];
            [forget setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
            [buttons addObject:forget];
        }
        UIStackView* br = [[UIStackView alloc] initWithArrangedSubviews:buttons];
        br.spacing = 10;
        [card.stack addArrangedSubview:br];
    }
    [c addArrangedSubview:card];

    // ---- play
    const BOOL ready = _source == 0 && _haveScan && _scan.ready() && !_incomplete;
    VIaGradientButton* play = [VIaGradientButton buttonWithTitle:@"Play" symbol:@"play.fill" style:VIaButtonStylePrimary];
    play.enabled = ready;
    [play addTarget:self action:@selector(playTapped) forControlEvents:UIControlEventTouchUpInside];
    [c addArrangedSubview:play];
    NSString* note = nil;
    if ([VIaEngineBridge state] == VIaEngineStateNotLinked)
        note = @"The engine is not part of this build yet, so Play opens the game screen and reports that plainly instead of starting a title.";
    else if (![VIaEngineBridge jitAvailable])
        note = [NSString stringWithFormat:@"%@. Open the Device tab and follow the JIT card, then press Play.", [NSString stringWithUTF8String:[VIaJit advice].headline.c_str()] ?: @"JIT is not ready"];
    else if (_incomplete)
        note = @"The last unpack did not finish, so Play is off. Import the archive again, or remove the game and start over.";
    else if (!ready)
        note = @"Import a game folder, or a ZIP or RAR archive, to enable Play.";
    if (note) [c addArrangedSubview:[VIaRows caption:note]];

    // ---- setup
    VIaCardView* setup = [[VIaCardView alloc] initWithTitle:@"First run" symbol:@"hammer.fill"];
    [setup.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"Shader data is prepared on a computer"
                                             detail:@"tools/ios/build_shader_corpus.py (on a Mac: tools/mac/GTA-VI-Port-Mac.command) translates the title's shaders once from your own package: hours, about 22 GiB of work files. The phone never builds them; copy the apple folder it writes next to the game."]];
    [setup.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"No Torrent, no downloads, no unlocking"
                                             detail:@"GTA VI Port opens a folder, or unpacks a ZIP or RAR, that you already have. It never downloads game files, has no Torrent feature, and cannot open password-protected archives."]];
    [c addArrangedSubview:setup];
}

#pragma mark - actions

- (void)sourceChanged:(UISegmentedControl*)seg {
    _source = seg.selectedSegmentIndex;
    [self rebuild];
}

- (void)importTapped {
    UIDocumentPickerViewController* p =
        [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ] asCopy:NO];
    p.delegate = self;
    p.allowsMultipleSelection = NO;
    [self presentViewController:p animated:YES completion:nil];
}

// ZIP, RAR, or the parts of a RAR (Game.part1.rar, Game.part2.rar ... or Game.rar with Game.r00 ...): several files can be picked at
// once. Opened in place (asCopy NO), so a 100 GB archive is not copied just to be looked at.
- (void)importArchiveTapped {
    UIDocumentPickerViewController* p =
        [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeData ] asCopy:NO];
    p.delegate = self;
    p.allowsMultipleSelection = YES;
    _archivePicker = p;
    [self presentViewController:p animated:YES completion:nil];
}

- (void)importArchiveURLs:(NSArray<NSURL*>*)urls autoConfirm:(BOOL)autoConfirm {
    if (!urls.count) return;
    __weak VIaLibraryViewController* weak = self;
    // When the current game was unpacked from an archive the importer asks whether to add to it or replace it.
    [VIaArchiveImporter importURLs:urls from:self existingRel:_extractedRel autoConfirm:autoConfirm completion:^(NSString* rel) {
        if (rel.length) [weak adoptExtractedRel:rel];
    }];
}

- (void)importArchiveAtPaths:(NSArray<NSString*>*)paths autoConfirm:(BOOL)autoConfirm {
    NSMutableArray<NSURL*>* urls = [NSMutableArray array];
    for (NSString* p in paths) [urls addObject:[NSURL fileURLWithPath:p]];
    [self importArchiveURLs:urls autoConfirm:autoConfirm];
}

// The document picker dismisses itself right after it calls its delegate, and UIKit drops a sheet or an alert presented in that same
// moment. So the import starts once the picker is gone (and its animation has had a beat to finish).
- (void)runWhenPickerGone:(void (^)(void))block tries:(int)tries {
    if ((self.presentedViewController == nil && !self.isBeingPresented) || tries <= 0) {
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(0.3 * NSEC_PER_SEC)), dispatch_get_main_queue(), block);
        return;
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(0.1 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [self runWhenPickerGone:block tries:tries - 1];
    });
}

// Unpacks the app did not live to finish, other than one into the game on this screen: {folder, archive}. Without this their files, tens of
// GB, would sit in the app's storage with nothing on screen that says so.
- (NSArray<NSDictionary<NSString*, NSString*>*>*)unfinishedUnpacks {
    NSMutableArray* out = [NSMutableArray array];
    if ([VIaArchiveImporter isRunning]) return out;
    for (const auto& u : via::app::find_unfinished_unpacks([VIaArchiveImporter gamesRootPath].fileSystemRepresentation)) {
        NSString* folder = [NSString stringWithUTF8String:u.dir.c_str()].lastPathComponent ?: @"";
        if (!folder.length || [[@"Games" stringByAppendingPathComponent:folder] isEqualToString:_extractedRel]) continue;
        [out addObject:@{@"folder" : folder, @"archive" : [NSString stringWithUTF8String:u.archive.c_str()] ?: @""}];
    }
    return out;
}

- (void)deleteUnfinishedTapped {
    NSArray<NSString*>* folders = [[self unfinishedUnpacks] valueForKey:@"folder"];
    if (!folders.count) return;
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Delete the unfinished files?"
                         message:[NSString stringWithFormat:@"“%@” is removed from GTA VI Port's storage. The archive it came from is not touched.",
                                                            [folders componentsJoinedByString:@"”, “"]]
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            for (NSString* f in folders) [VIaArchiveImporter deleteGameAtRelative:[@"Games" stringByAppendingPathComponent:f]];
            dispatch_async(dispatch_get_main_queue(), ^{ [self rebuild]; });
        });
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)forgetTapped {
    if (!_extractedRel.length) {
        [self forgetDeletingFiles:NO];
        return;
    }
    // A game that lives inside the app: say what happens to its files (the Files app shows them, so keeping them is a real choice).
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Remove this game?"
                         message:[NSString stringWithFormat:@"“%@” is stored inside GTA VI Port (%@). Delete the unpacked files to get the space back, "
                                                            @"or keep them (the Files app shows them under GTA VI Port, Games) and only remove the game from this screen.",
                                                            _extractedRel.lastPathComponent,
                                                            _storedKnown ? [VIaTheme formatBytes:_storedBytes] : @"size not counted yet"]
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Delete files" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        [self forgetDeletingFiles:YES];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Keep files" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self forgetDeletingFiles:NO];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)forgetDeletingFiles:(BOOL)deleteFiles {
    NSString* rel = _extractedRel;
    if (_folderURL) [_folderURL stopAccessingSecurityScopedResource];
    _folderURL = nil;
    _extractedRel = nil;
    _haveScan = NO;
    _incomplete = NO;
    _storedKnown = NO;
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d removeObjectForKey:kBookmarkKey];
    [d removeObjectForKey:kExtractedKey];
    const BOOL deleting = deleteFiles && rel.length;
    [VIaLog add:@"game %@%@", rel.length ? @"forgotten" : @"folder forgotten", deleting ? @", deleting its unpacked files" : @""];
    [self rebuild];
    if (!deleting) return;
    // Tens of GB in many files take a while to remove: off the main thread.
    __weak VIaLibraryViewController* weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        const BOOL ok = [VIaArchiveImporter deleteGameAtRelative:rel];
        dispatch_async(dispatch_get_main_queue(), ^{
            VIaLibraryViewController* me = weak;
            if (!me || ok) return;
            UIAlertController* a = [UIAlertController
                alertControllerWithTitle:@"Some files could not be deleted"
                                 message:@"Remove the rest in the Files app: GTA VI Port, then Games."
                          preferredStyle:UIAlertControllerStyleAlert];
            [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
            [me presentViewController:a animated:YES completion:nil];
        });
    });
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    if (controller == _archivePicker) {
        _archivePicker = nil;
        if (urls.count) [self runWhenPickerGone:^{ [self importArchiveURLs:urls autoConfirm:NO]; } tries:30];
        return;
    }
    NSURL* url = urls.firstObject;
    if (!url) return;
    [self adoptFolder:url];
    NSError* error = nil;
    NSData* bm = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&error];
    if (!bm) [VIaLog error:@"This folder cannot be remembered for the next launch: %@", error.localizedDescription];
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    if (bm) [d setObject:bm forKey:kBookmarkKey];
    [d removeObjectForKey:kExtractedKey];  // the folder just picked is the game now; files unpacked earlier stay where they are
}

- (void)restoreBookmark {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    NSString* rel = [d stringForKey:kExtractedKey];
    if (rel.length) {
        NSString* abs = [VIaArchiveImporter absolutePathForRelative:rel];
        BOOL isDir = NO;
        if (abs.length && [NSFileManager.defaultManager fileExistsAtPath:abs isDirectory:&isDir] && isDir) {
            [self adoptFolder:[NSURL fileURLWithPath:abs isDirectory:YES] extractedRel:rel];
            return;
        }
        [VIaLog warn:@"the unpacked game %@ is gone; forgotten", rel];  // deleted in the Files app, or the app was reinstalled
        [d removeObjectForKey:kExtractedKey];
    }
    NSData* bm = [d dataForKey:kBookmarkKey];
    if (!bm) return;
    BOOL stale = NO;
    NSError* error = nil;
    NSURL* url = [NSURL URLByResolvingBookmarkData:bm options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:&error];
    if (!url) [VIaLog error:@"The game folder chosen earlier cannot be opened: %@", error.localizedDescription];
    else if (stale) [VIaLog warn:@"The game folder chosen earlier has moved; choose it again if it does not open"];
    if (url) [self adoptFolder:url];
}

- (void)adoptFolderAtPath:(NSString*)path {
    [self adoptFolder:[NSURL fileURLWithPath:path isDirectory:YES]];
}

- (void)adoptFolder:(NSURL*)url {
    [self adoptFolder:url extractedRel:nil];
}

// A folder the importer has just filled (or added to): it becomes the game, and is remembered by its path inside Documents.
- (void)adoptExtractedRel:(NSString*)rel {
    NSString* abs = [VIaArchiveImporter absolutePathForRelative:rel];
    if (!abs.length) return;
    [self adoptFolder:[NSURL fileURLWithPath:abs isDirectory:YES] extractedRel:rel];
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    [d setObject:rel forKey:kExtractedKey];
    [d removeObjectForKey:kBookmarkKey];
}

- (void)adoptFolder:(NSURL*)url extractedRel:(nullable NSString*)rel {
    if (_folderURL) [_folderURL stopAccessingSecurityScopedResource];
    _folderURL = url;
    _extractedRel = rel.length ? [rel copy] : nil;
    _storedKnown = NO;
    _storedBytes = 0;
    if (!_extractedRel && ![url startAccessingSecurityScopedResource])  // the app's own folders need no scope
        [VIaLog warn:@"iOS gave no access rights for %@; reading it may fail", url.lastPathComponent];
    _scan = via::app::scan_game_folder(std::string(url.fileSystemRepresentation), _extractedRel ? kExtractedScanDepth : 1);
    _incomplete = _extractedRel && [NSFileManager.defaultManager fileExistsAtPath:[url.path stringByAppendingPathComponent:@(via::app::kIncompleteMarker)]];
    _haveScan = YES;
    [VIaLog add:@"%@ %@: %@", _extractedRel ? @"unpacked game" : @"folder", url.lastPathComponent,
                _incomplete ? @"unpacking did not finish" : (_scan.ready() ? @"ready" : @"not ready")];
    for (const auto& p : _scan.problems) [VIaLog error:@"Game files: %@", [NSString stringWithUTF8String:p.c_str()] ?: @""];
    if ([VIaDeveloperMode isDeveloperBuild]) [VIaCodeDesk.shared useShaderFolder:@(_scan.shader_dir.c_str())];
    if (_extractedRel) [self countStoredBytes];
    if (self.isViewLoaded) [self rebuild];
}

// How much room the unpacked game takes: counted in the background (a game is tens of thousands of files).
- (void)countStoredBytes {
    NSString* rel = _extractedRel;
    NSString* abs = rel.length ? [VIaArchiveImporter absolutePathForRelative:rel] : @"";
    if (!abs.length) return;
    __weak VIaLibraryViewController* weak = self;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        const uint64_t n = [VIaArchiveImporter bytesUnderPath:abs];
        dispatch_async(dispatch_get_main_queue(), ^{
            VIaLibraryViewController* me = weak;
            if (!me || ![me->_extractedRel isEqualToString:rel]) return;  // another game was chosen meanwhile
            me->_storedBytes = n;
            me->_storedKnown = YES;
            if (me.isViewLoaded) [me rebuild];
        });
    });
}

- (NSDictionary<NSString*, id>*)gameFacts {
    NSMutableDictionary<NSString*, id>* f = [NSMutableDictionary new];
    f[@"present"] = @(_haveScan);
    if (!_haveScan) return f;
    f[@"ready"] = @(_scan.ready());
    f[@"incomplete"] = @(_incomplete);
    f[@"package"] = [NSString stringWithUTF8String:_scan.package_dir.c_str()] ?: @"";
    if (!_scan.executables.empty()) f[@"executable"] = [NSString stringWithUTF8String:_scan.executables.front().c_str()] ?: @"";
    if (!_scan.shader_dir.empty()) f[@"shaders"] = [NSString stringWithUTF8String:_scan.shader_dir.c_str()] ?: @"";
    f[@"shaderHashes"] = @(_scan.shader_native_hashes);
    f[@"shaderIndexBytes"] = @(_scan.shader_index_bytes);
    NSMutableArray<NSString*>* problems = [NSMutableArray new];
    for (const std::string& p : _scan.problems) [problems addObject:[NSString stringWithUTF8String:p.c_str()] ?: @""];
    f[@"problems"] = problems;
    return f;
}

- (void)playTapped {
    if (!(_haveScan && _scan.ready())) return;
    [self presentGameScreen];
}

- (void)presentGameScreen {
    NSString* pkg = _haveScan ? [NSString stringWithUTF8String:_scan.package_dir.c_str()] : @"";
    NSString* exe = (_haveScan && !_scan.executables.empty()) ? [NSString stringWithUTF8String:_scan.executables.front().c_str()] : @"";
    VIaGameViewController* game = [VIaGameViewController new];
    game.modalPresentationStyle = UIModalPresentationFullScreen;
    __weak VIaLibraryViewController* weakSelf = self;
    [self presentViewController:game animated:YES completion:^{
        if (!pkg.length) return;  // screenshot/preview path: the game screen without a title
        [VIaLog add:@"Play: starting the engine for %@", pkg.lastPathComponent];
        [game engineStarting];
        NSString* shaders = (_haveScan && !_scan.shader_dir.empty()) ? [NSString stringWithUTF8String:_scan.shader_dir.c_str()] : nil;
        [VIaEngineBridge launchWithPackageDir:pkg executable:exe shaderDir:shaders metalLayer:(__bridge void*)game.surface.metalLayer
                                   completion:^(NSString* error) {
            if (error) [VIaLog error:@"Could not start: %@", error];
            else [VIaLog add:@"The engine ended normally"];
            [weakSelf dismissViewControllerAnimated:YES completion:^{
                if (!error) return;
                UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Could not start"
                                                                           message:error
                                                                    preferredStyle:UIAlertControllerStyleAlert];
                [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
                [weakSelf presentViewController:a animated:YES completion:nil];
            }];
        }];
    }];
}
@end
