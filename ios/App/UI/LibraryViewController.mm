#import "LibraryViewController.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "Components.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "JitBridge.h"
#import "GameFolder.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "Settings.h"
#import "Theme.h"

#include <string>

static NSString* const kBookmarkKey = @"via.gameFolderBookmark";

@implementation VIaLibraryViewController {
    NSURL* _folderURL;  // security-scoped; access stays open while the engine may read it
    via::app::Scan _scan;
    BOOL _haveScan;
    NSInteger _source;  // 0 Xbox package, 1 PC files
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
    NSArray* chips = @[
        [VIaChipView chip:linked ? @"Engine linked" : @"Engine not linked" symbol:@"cpu"
                   status:linked ? VIaStatusOK : VIaStatusWarn],
        [VIaChipView chip:jit ? @"JIT on" : @"JIT off" symbol:@"bolt.fill" status:jit ? VIaStatusOK : VIaStatusWarn],
        [VIaChipView chip:[NSString stringWithFormat:@"%.0f GB RAM", [VIaDeviceInfo physicalMemory] / 1e9]
                   symbol:@"memorychip" status:VIaStatusInfo],
        [VIaChipView chip:[NSString stringWithFormat:@"%@ free", [VIaTheme formatBytes:free]] symbol:@"internaldrive"
                   status:free >= via::app::kRequiredFreeBytes ? VIaStatusOK : VIaStatusWarn],
    ];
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
    const BOOL ready = _haveScan && _scan.ready();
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
    s.text = ready ? [NSString stringWithFormat:@"Xbox package  ·  %zu executable%@", _scan.executables.size(),
                                               _scan.executables.size() == 1 ? @"" : @"s"]
                   : @"Pick the folder that directly contains shaders.rpf";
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
                                                                                          : [shown stringByAppendingString:@"  ·  native_hashes.txt is missing beside index.json (tools/setup.sh writes it), so the native pipeline states are off"]]];
                } else {
                    [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn text:@"Translated shaders not found"
                                                            detail:@"Run tools/setup.sh on a Mac with your package, then copy the folder it writes (build/shaders_vk/apple/spirv, the one with index.json) into this game folder. Play starts the engine anyway, but no pipeline that needs a shader can be built without them."]];
                }
            }
            for (const auto& p : s.problems)
                [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad text:[NSString stringWithUTF8String:p.c_str()] detail:nil]];
            NSNumber* avail = nil;
            [_folderURL getResourceValue:&avail forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
            if (avail) {
                const BOOL enough = avail.unsignedLongLongValue >= via::app::kRequiredFreeBytes;
                [card.stack addArrangedSubview:[VIaRows status:enough ? VIaStatusOK : VIaStatusWarn
                                                          text:[NSString stringWithFormat:@"%@ free on that volume", [VIaTheme formatBytes:avail.unsignedLongLongValue]]
                                                        detail:[NSString stringWithFormat:@"The setup step needs %.0f GiB", via::app::kRequiredFreeBytes / double(1ull << 30)]]];
            }
        } else {
            [card.stack addArrangedSubview:[VIaRows caption:@"The game files stay where they are: the app reads them in place from the Files app and never copies or changes them."]];
        }
        VIaGradientButton* imp = [VIaGradientButton buttonWithTitle:_folderURL ? @"Change folder" : @"Import game folder"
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
    const BOOL ready = _source == 0 && _haveScan && _scan.ready();
    VIaGradientButton* play = [VIaGradientButton buttonWithTitle:@"Play" symbol:@"play.fill" style:VIaButtonStylePrimary];
    play.enabled = ready;
    [play addTarget:self action:@selector(playTapped) forControlEvents:UIControlEventTouchUpInside];
    [c addArrangedSubview:play];
    NSString* note = nil;
    if ([VIaEngineBridge state] == VIaEngineStateNotLinked)
        note = @"The engine is not part of this build yet, so Play opens the game screen and reports that plainly instead of starting a title.";
    else if (![VIaEngineBridge jitAvailable])
        note = [NSString stringWithFormat:@"%@. Open the Device tab and follow the JIT card, then press Play.", [NSString stringWithUTF8String:[VIaJit advice].headline.c_str()] ?: @"JIT is not ready"];
    else if (!ready)
        note = @"Import a game folder to enable Play.";
    if (note) [c addArrangedSubview:[VIaRows caption:note]];

    // ---- setup
    VIaCardView* setup = [[VIaCardView alloc] initWithTitle:@"First run" symbol:@"hammer.fill"];
    [setup.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"Shader data is prepared on a Mac"
                                             detail:@"tools/setup.sh translates the title's shaders once (about 36 GiB written, many hours). The phone never builds them; the result is copied next to the game."]];
    [setup.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"No Torrent or download features"
                                             detail:@"GTA VI Port only opens a folder you already have. It does not fetch, unpack or unlock game packages."]];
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

- (void)forgetTapped {
    if (_folderURL) [_folderURL stopAccessingSecurityScopedResource];
    _folderURL = nil;
    _haveScan = NO;
    [NSUserDefaults.standardUserDefaults removeObjectForKey:kBookmarkKey];
    [VIaLog add:@"game folder forgotten"];
    [self rebuild];
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    NSURL* url = urls.firstObject;
    if (!url) return;
    [self adoptFolder:url];
    NSData* bm = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:nil];
    if (bm) [NSUserDefaults.standardUserDefaults setObject:bm forKey:kBookmarkKey];
}

- (void)restoreBookmark {
    NSData* bm = [NSUserDefaults.standardUserDefaults dataForKey:kBookmarkKey];
    if (!bm) return;
    BOOL stale = NO;
    NSURL* url = [NSURL URLByResolvingBookmarkData:bm options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:nil];
    if (url) [self adoptFolder:url];
}

- (void)adoptFolderAtPath:(NSString*)path {
    [self adoptFolder:[NSURL fileURLWithPath:path isDirectory:YES]];
}

- (void)adoptFolder:(NSURL*)url {
    if (_folderURL) [_folderURL stopAccessingSecurityScopedResource];
    _folderURL = url;
    [url startAccessingSecurityScopedResource];
    _scan = via::app::scan_game_folder(std::string(url.fileSystemRepresentation));
    _haveScan = YES;
    [VIaLog add:@"folder %@: %@", url.lastPathComponent, _scan.ready() ? @"ready" : @"not ready"];
    for (const auto& p : _scan.problems) [VIaLog add:@"  problem: %@", [NSString stringWithUTF8String:p.c_str()] ?: @""];
    if (self.isViewLoaded) [self rebuild];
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
            [VIaLog add:@"engine returned: %@", error ?: @"clean exit"];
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
