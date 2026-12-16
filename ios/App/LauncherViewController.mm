#import "LauncherViewController.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "EngineBridge.h"
#import "GameFolder.h"
#import "MetalSurface.h"

#include <string>

static NSString* const kBookmarkKey = @"via.gameFolderBookmark";

@interface VIaGameViewController : UIViewController
@property(nonatomic, strong) VIaMetalSurface* surface;
@end
@implementation VIaGameViewController
- (void)loadView {
    self.surface = [[VIaMetalSurface alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = self.surface;
}
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end

@interface VIaLauncherViewController ()
@property(nonatomic, strong) UISegmentedControl* source;
@property(nonatomic, strong) UILabel* engineLabel;
@property(nonatomic, strong) UITextView* report;
@property(nonatomic, strong) UIButton* importButton;
@property(nonatomic, strong) UIButton* startButton;
@property(nonatomic, strong) NSURL* folderURL;  // security-scoped; access stays open while the engine may read it
@property(nonatomic, assign) via::app::Scan scan;
@end

@implementation VIaLauncherViewController

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = [UIColor colorWithWhite:0.07 alpha:1];

    UILabel* title = [UILabel new];
    title.text = @"PORT BETA";
    title.textColor = UIColor.whiteColor;
    title.font = [UIFont systemFontOfSize:34 weight:UIFontWeightHeavy];

    self.engineLabel = [UILabel new];
    self.engineLabel.numberOfLines = 0;
    self.engineLabel.font = [UIFont monospacedSystemFontOfSize:12 weight:UIFontWeightRegular];

    self.source = [[UISegmentedControl alloc] initWithItems:@[ @"Xbox package", @"PC files" ]];
    self.source.selectedSegmentIndex = 0;
    [self.source addTarget:self action:@selector(sourceChanged) forControlEvents:UIControlEventValueChanged];

    self.importButton = [self button:@"Import game folder…" action:@selector(importTapped)];
    self.startButton = [self button:@"Start" action:@selector(startTapped)];
    self.startButton.enabled = NO;

    self.report = [UITextView new];
    self.report.editable = NO;
    self.report.backgroundColor = [UIColor colorWithWhite:0.12 alpha:1];
    self.report.textColor = [UIColor colorWithWhite:0.85 alpha:1];
    self.report.font = [UIFont monospacedSystemFontOfSize:13 weight:UIFontWeightRegular];
    self.report.layer.cornerRadius = 8;

    UIStackView* stack = [[UIStackView alloc] initWithArrangedSubviews:@[
        title, self.engineLabel, self.source, self.importButton, self.report, self.startButton
    ]];
    stack.axis = UILayoutConstraintAxisVertical;
    stack.spacing = 12;
    stack.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:stack];
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [stack.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:20],
        [stack.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-20],
        [stack.topAnchor constraintEqualToAnchor:g.topAnchor constant:16],
        [stack.bottomAnchor constraintEqualToAnchor:g.bottomAnchor constant:-16],
    ]];

    [self refreshEngineStatus];
    [self restoreBookmark];
    if (!self.folderURL) [self showReport:@"No game folder yet.\nTap “Import game folder…” and pick the Xbox package "
                                         @"folder (the one that directly contains shaders.rpf) in the Files app."];
}

- (UIButton*)button:(NSString*)text action:(SEL)sel {
    UIButtonConfiguration* c = [UIButtonConfiguration filledButtonConfiguration];
    c.title = text;
    UIButton* b = [UIButton buttonWithConfiguration:c primaryAction:nil];
    [b addTarget:self action:sel forControlEvents:UIControlEventTouchUpInside];
    return b;
}

- (void)refreshEngineStatus {
    const BOOL linked = [VIaEngineBridge state] == VIaEngineStateLinked;
    const BOOL jit = [VIaEngineBridge jitAvailable];
    self.engineLabel.text = [NSString stringWithFormat:@"engine: %@\njit:    %@",
                             linked ? @"linked" : @"NOT linked in this build",
                             jit ? @"enabled" : @"off (needs a JIT-enabling tool)"];
    self.engineLabel.textColor = (linked && jit) ? [UIColor colorWithRed:0.5 green:0.9 blue:0.55 alpha:1]
                                                 : [UIColor colorWithRed:1 green:0.75 blue:0.25 alpha:1];
}

- (void)showReport:(NSString*)text { self.report.text = text; }

- (void)sourceChanged {
    if (self.source.selectedSegmentIndex == 1) {
        [self showReport:@"PC files are not supported: the engine reads the Xbox package layout only. Choose “Xbox "
                         @"package”."];
        self.importButton.enabled = NO;
        self.startButton.enabled = NO;
    } else {
        self.importButton.enabled = YES;
        if (self.folderURL) [self scanCurrentFolder];
        else [self showReport:@"No game folder yet."];
    }
}

- (void)importTapped {
    UIDocumentPickerViewController* p =
        [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ] asCopy:NO];
    p.delegate = self;
    p.allowsMultipleSelection = NO;
    [self presentViewController:p animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    NSURL* url = urls.firstObject;
    if (!url) return;
    [self adoptFolder:url];
    NSError* err = nil;
    NSData* bm = [url bookmarkDataWithOptions:0 includingResourceValuesForKeys:nil relativeToURL:nil error:&err];
    if (bm) [NSUserDefaults.standardUserDefaults setObject:bm forKey:kBookmarkKey];
}

- (void)restoreBookmark {
    NSData* bm = [NSUserDefaults.standardUserDefaults dataForKey:kBookmarkKey];
    if (!bm) return;
    BOOL stale = NO;
    NSURL* url = [NSURL URLByResolvingBookmarkData:bm options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:nil];
    if (url) [self adoptFolder:url];
}

- (void)adoptFolder:(NSURL*)url {
    if (self.folderURL) [self.folderURL stopAccessingSecurityScopedResource];
    self.folderURL = url;
    [url startAccessingSecurityScopedResource];
    [self scanCurrentFolder];
}

- (void)scanCurrentFolder {
    self.scan = via::app::scan_game_folder(std::string(self.folderURL.fileSystemRepresentation));
    const via::app::Scan& s = self.scan;
    NSMutableString* r = [NSMutableString stringWithFormat:@"folder: %@\n\n", self.folderURL.path];
    if (s.layout == via::app::Layout::XboxPackage) {
        [r appendFormat:@"[ok] Xbox package: %s\n", s.package_dir.c_str()];
        [r appendFormat:@"[ok] shaders.rpf: %.2f GiB\n", s.shaders_rpf_bytes / double(1ull << 30)];
        for (const auto& e : s.executables) [r appendFormat:@"[ok] executable: %s\n", e.c_str()];
    }
    for (const auto& p : s.problems) [r appendFormat:@"[!!] %s\n", p.c_str()];

    NSNumber* avail = nil;
    [self.folderURL getResourceValue:&avail forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
    if (avail) {
        const BOOL enough = avail.unsignedLongLongValue >= via::app::kRequiredFreeBytes;
        [r appendFormat:@"%@ free space: %.1f GiB (setup needs %.0f GiB)\n", enough ? @"[ok]" : @"[!!]",
                        avail.unsignedLongLongValue / double(1ull << 30), via::app::kRequiredFreeBytes / double(1ull << 30)];
    }
    [r appendString:@"\nThe game files stay where they are; the app reads them in place. The translated shader data "
                    @"is built on a Mac with tools/setup.sh and is not created on the phone."];
    [self showReport:r];
    self.startButton.enabled = s.ready() && self.source.selectedSegmentIndex == 0;
}

- (void)startTapped {
    const via::app::Scan& s = _scan;
    if (!s.ready()) return;
    NSString* pkg = [NSString stringWithUTF8String:s.package_dir.c_str()];
    NSString* exe = [NSString stringWithUTF8String:s.executables.front().c_str()];

    VIaGameViewController* game = [VIaGameViewController new];
    game.modalPresentationStyle = UIModalPresentationFullScreen;
    __weak VIaLauncherViewController* weakSelf = self;
    [self presentViewController:game animated:NO completion:^{
        [VIaEngineBridge launchWithPackageDir:pkg executable:exe metalLayer:(__bridge void*)game.surface.metalLayer
                                   completion:^(NSString* error) {
            [weakSelf dismissViewControllerAnimated:NO completion:^{
                [weakSelf refreshEngineStatus];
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
