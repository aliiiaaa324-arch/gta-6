#import "RootViewController.h"

#import "CodeDesk.h"
#import "CodePageViewController.h"
#import "CodeViewController.h"
#import "Components.h"
#import "Console.h"
#import "ControlsViewController.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "FrameTestScreen.h"
#import "Game.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "PadEditorViewController.h"
#import "PageViewController.h"
#import "PlayViewController.h"
#import "SettingsViewController.h"
#import "Setup.h"
#import "SetupViewController.h"
#import "Tour.h"

#include <algorithm>

using via::app::Check;

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }
static const CGFloat kBar = 64;  // its height, of a page 375 high

static const VIaPage kOrder[] = {VIaPagePlay, VIaPageSettings, VIaPageControls, VIaPageSupport, VIaPageCode};  // from left to right

@implementation VIaRootViewController {
    VIaPlayViewController* _play;
    VIaSetupViewController* _setup;
    VIaSettingsViewController* _settings;
    VIaControlsViewController* _controls;
    VIaCodePageViewController* _code;
    UIViewController* _shown;
    VIaPills* _nav;
    VIaLogo* _name;
    UILabel* _by;
}

+ (VIaRootViewController*)over:(UIViewController*)page {
    UIViewController* up = page.parentViewController;
    return [up isKindOfClass:VIaRootViewController.class] ? (VIaRootViewController*)up : nil;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _play = [VIaPlayViewController new];
    _setup = [VIaSetupViewController new];
    _settings = [VIaSettingsViewController new];
    _controls = [VIaControlsViewController new];
    _code = [VIaCodePageViewController new];

    __weak VIaRootViewController* weak = self;
    _nav = [VIaPills new];
    _nav.tapped = ^(NSInteger i) { weak.page = kOrder[i]; };
    [self.view addSubview:_nav];

    _name = [[VIaLogo alloc] initWithHeight:U(38) whole:NO];
    NSString* version = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    _by = [VIaRows label:[NSString stringWithFormat:@"by osama  ·  %@%@", version, [VIaDeveloperMode isDeveloperBuild] ? @"  ·  Developer" : @""] size:U(11.6) weight:UIFontWeightMedium color:VIaTheme.textSecondary];
    _by.adjustsFontSizeToFitWidth = YES;
    for (UIView* v in @[ _name, _by ]) [self.view addSubview:v];
    [VIaDeveloperMode attachUnlockTo:_name];

    [self showPages];
    self.page = VIaPagePlay;
    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self selector:@selector(showPages) name:VIaConsoleDidChange object:nil];
    for (NSNotificationName each in @[ VIaSetupDidChange, UIApplicationDidBecomeActiveNotification ]) [center addObserver:self selector:@selector(showCount) name:each object:nil];
    [center addObserver:self selector:@selector(lookForDropped) name:UIApplicationDidBecomeActiveNotification object:nil];  // back from the Files app
    [self showCount];
    [VIaLog add:@"Started " VIA_APP_NAME];
    [self greet];
}

// The logo, large, over the first page for a moment after the start. It takes no touches: the page under it works already.
- (void)greet {
    UIView* cover = [[UIView alloc] initWithFrame:self.view.bounds];
    cover.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    cover.backgroundColor = [VIaTheme hex:0x220126 alpha:1];  // the logo's own ground
    cover.userInteractionEnabled = NO;
    VIaLogo* logo = [[VIaLogo alloc] initWithHeight:U(250) whole:YES];
    logo.translatesAutoresizingMaskIntoConstraints = NO;
    logo.alpha = 0;
    [cover addSubview:logo];
    [self.view addSubview:cover];
    [NSLayoutConstraint activateConstraints:@[
        [logo.centerXAnchor constraintEqualToAnchor:cover.centerXAnchor],
        [logo.centerYAnchor constraintEqualToAnchor:cover.centerYAnchor],
    ]];
    [UIView animateWithDuration:0.35 animations:^{ logo.alpha = 1; } completion:^(BOOL) {
        [UIView animateWithDuration:0.35 delay:0.7 options:UIViewAnimationOptionCurveEaseIn animations:^{ cover.alpha = 0; } completion:^(BOOL) { [cover removeFromSuperview]; }];
    }];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const CGFloat w = self.view.bounds.size.width, margin = [VIaPageViewController marginOf:self.view];
    const CGSize nav = [_nav systemLayoutSizeFittingSize:UILayoutFittingCompressedSize], name = _name.intrinsicContentSize;
    _nav.frame = CGRectMake(w - margin - nav.width, U(17), nav.width, nav.height);
    const CGFloat middle = U(17) + nav.height / 2;
    _name.frame = CGRectMake(margin, middle - name.height / 2, ceil(name.width), name.height);
    const CGFloat by = CGRectGetMaxX(_name.frame) + U(9);
    _by.frame = CGRectMake(by, middle - U(8.4), MIN(ceil(_by.intrinsicContentSize.width), CGRectGetMinX(_nav.frame) - by - U(8)), U(18));
    [self placePage];
}

- (void)viewSafeAreaInsetsDidChange {
    [super viewSafeAreaInsetsDidChange];
    [self.view setNeedsLayout];
}

// The pages keep clear of the bar; whatever iOS leaves out at the top in landscape is under it.
- (void)placePage {
    _shown.additionalSafeAreaInsets = UIEdgeInsetsMake(U(kBar) - self.view.safeAreaInsets.top, 0, 0, 0);
    _shown.view.frame = self.view.bounds;
}

// VIaConsole.state is always off in the normal build.
- (void)showPages {
    const BOOL code = VIaConsole.state != VIaConsoleOff;
    if (_nav.names.count == (code ? 5 : 4)) return;
    NSArray* all = @[ @"Play", @"Settings", @"Controls", @"Support" ];
    _nav.names = code ? [all arrayByAddingObject:@"Code"] : all;
    [self.view setNeedsLayout];
    if (_shown == _code && !code) self.page = VIaPageSettings;  // where the menu is brought back
}

- (void)showCount {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    [_nav setCount:count_of(checks, Check::State::Problem) + count_of(checks, Check::State::ToDo) of:3];
    [self.view setNeedsLayout];
}

- (void)setPage:(VIaPage)page {
    UIViewController* next = @[ _play, _setup, _settings, _controls, _code ][MIN(page, VIaPageCode)];
    _page = page;
    _nav.chosen = std::find(std::begin(kOrder), std::end(kOrder), page) - std::begin(kOrder);
    VIaTheme.accent = (const VIaAccent[]){VIaAccentPlay, VIaAccentSupport, VIaAccentSettings, VIaAccentControls, VIaAccentCode}[MIN(page, VIaPageCode)];
    if (next == _shown) return;
    UIViewController* last = _shown;
    [last willMoveToParentViewController:nil];
    [last.view removeFromSuperview];
    [last removeFromParentViewController];
    _shown = next;
    [self addChildViewController:next];
    [self placePage];
    [self.view insertSubview:next.view atIndex:0];
    [next didMoveToParentViewController:self];
    if (!last) return;
    next.view.alpha = 0;
    [UIView animateWithDuration:0.15 animations:^{ next.view.alpha = 1; }];
}

- (void)openSettings:(NSString*)section {
    [_settings openSection:section];
    self.page = VIaPageSettings;
}
- (void)openControls:(NSString*)section {
    [_controls openSection:section];
    self.page = VIaPageControls;
}
- (void)editButtons { [VIaPadEditorViewController editOver:self done:nil]; }

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }

- (void)lookForDropped { [VIaGame.shared lookForDroppedFrom:self]; }

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    [self lookForDropped];
#if TARGET_OS_SIMULATOR
    static dispatch_once_t once;
    dispatch_once(&once, ^{ [self followLaunchArguments]; });
#endif
}

#if TARGET_OS_SIMULATOR
// For the screenshot run:
//   -via-fixture PATH          a game folder opened as if it had been picked
//   -via-import-archive PATH   what was picked, taken through the real import: archives, files or a folder, with a | between several
//   -via-open-picker WHAT      the file window for a folder, or for files; menu: the question before it
//   -via-sure 1                what is asked and told while a game is added is answered with yes
//   -via-tab N                 the page: 0 Play, 1 Support, 2 Settings, 3 Controls, 4 Code
//   -via-section NAME          its section
//   -via-page NAME             over it: details, layers, game, menu (the menu over the game screen)
//   -via-edit NAME             the editor of the on-screen buttons with that one chosen
//   -via-edit-size N           and that one N times as large as usual
//   -via-demo-pad 1            a labelled SIMULATED DualSense: the Simulator cannot attach a controller
//   -via-jit-standin 1         the code memory prepared as a phone with TXM has it, minus the debugger
//   -via-selftest 1            the engine test
//   -via-play 1                the Play button pressed once it starts the game
//   -via-frame-test 1          the frame test; with -via-demo-frames 1 without the engine
//   -via-tour FILE             a film: Tour.h; -via-tour-slow N
//   -via-scroll POINTS, -via-scroll-card TITLE   the page on top scrolled down, 99999 to its end, or to the card with that title
// In the developer build only:
//   -via-developer 1           the developer options on for this launch
//   -via-devtests 1            the internal tests opened and run in full; 2: only opened, with the results of the last run
//   -via-ask-developer-code 1  the question for the code
//   -via-do "STEP; STEP"       in the code screens, a second after each other: code NAME:LINE, changes NAME, problem (the newest one that has
//                              code opens it), type TEXT, typefile PATH, press BUTTON, fix PATH (that text is pasted), wait SECONDS
- (void)followLaunchArguments {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    if (NSString* folder = [d stringForKey:@"via-fixture"]; folder.length) [VIaGame.shared useFolderAtPath:folder];
    if (NSString* archive = [d stringForKey:@"via-import-archive"]; archive.length) [VIaGame.shared pickPaths:[archive componentsSeparatedByString:@"|"] from:_play];
    if (NSString* what = [d stringForKey:@"via-open-picker"]; what.length) [VIaGame.shared openPickerFor:what from:_play];
    if ([d objectForKey:@"via-tab"]) self.page = static_cast<VIaPage>([d integerForKey:@"via-tab"]);
    if (NSString* section = [d stringForKey:@"via-section"]; section.length) [(VIaPageViewController*)_shown openSection:section];
    if (NSString* button = [d stringForKey:@"via-edit"]; button.length)
        [VIaPadEditorViewController editOver:self done:^(VIaPadEditorViewController* editor) { [editor choose:button size:[d doubleForKey:@"via-edit-size"]]; }];
    if ([d boolForKey:@"via-jit-standin"]) [VIaSetup.shared fix:Check::Fix::EnableJit from:_setup];
    if ([d boolForKey:@"via-selftest"]) [VIaSetup.shared fix:Check::Fix::TestEngine from:_setup];
    if ([d boolForKey:@"via-ask-developer-code"]) [VIaDeveloperMode requestUnlockInWindow:self.view.window];
    [self openPage:[d stringForKey:@"via-page"]];
    if ([d boolForKey:@"via-frame-test"]) [VIaFrameTest startOver:self];
    if ([d boolForKey:@"via-play"]) {
        self.page = VIaPagePlay;
        [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer* timer) {
            if (!via::app::play_step([VIaSetup.shared checks]).starts_game) return;
            [timer invalidate];
            [self->_play.play sendActionsForControlEvents:UIControlEventTouchUpInside];
        }];
    }

    if (NSString* tour = [d stringForKey:@"via-tour"]; tour.length) return [VIaTour run:tour slow:[d doubleForKey:@"via-tour-slow"] over:self];

    const double points = [d doubleForKey:@"via-scroll"];
    NSString* card = [d stringForKey:@"via-scroll-card"];
    const auto scrollAfter = [self, points, card](double seconds) {
        if (points == 0 && !card.length) return;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self scrollBy:points orToCard:card]; });
    };
    const NSInteger tests = [d integerForKey:@"via-devtests"];
    if (tests) [_code openTestsOver:self running:tests == 1 done:^{ scrollAfter(0.6); }];
    if (tests != 1) scrollAfter(1.5);
    if (NSString* steps = [d stringForKey:@"via-do"]; steps.length) [self doSteps:[steps componentsSeparatedByString:@"; "] from:0];
}

- (void)doSteps:(NSArray<NSString*>*)steps from:(NSUInteger)i {
    if (i == steps.count) return;
    NSString* step = steps[i];
    const NSRange space = [step rangeOfString:@" "];
    NSString* verb = space.length ? [step substringToIndex:space.location] : step;
    NSString* rest = space.length ? [step substringFromIndex:NSMaxRange(space)] : @"";
    NSString* file = [verb isEqualToString:@"typefile"] || [verb isEqualToString:@"fix"] ? [NSString stringWithContentsOfFile:rest encoding:NSUTF8StringEncoding error:nil] : nil;
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    if ([verb isEqualToString:@"code"]) {
        NSArray<NSString*>* name = [rest componentsSeparatedByString:@":"];
        via::app::CodeRef ref = [desk codeNamed:via::app::std_of(name.firstObject)];
        ref.line = static_cast<size_t>(name.lastObject.integerValue);
        [VIaCodeScreens openCode:ref];
    } else if ([verb isEqualToString:@"changes"]) {
        [VIaCodeScreens openChanges:[desk codeNamed:via::app::std_of(rest)]];
    } else if ([verb isEqualToString:@"problem"]) {
        const std::vector<via::app::LogEntry> newest = VIaLogStore().newest(via::app::LogLevel::Warning, 50);
        for (auto e = newest.rbegin(); e != newest.rend(); ++e)
            if (const via::app::CodeRef ref = code_ref(e->text, [desk known]); ref.kind != via::app::CodeRef::Kind::None) {
                [VIaCodeScreens openCode:ref];
                break;
            }
    } else if ([verb isEqualToString:@"press"]) {
        [VIaCodeScreens press:rest];
    } else if ([verb isEqualToString:@"fix"]) {
        [_code takeFixes:file ?: @""];
    } else if ([verb hasPrefix:@"type"]) {
        [VIaCodeScreens typeText:file ?: rest];
    }
    const double seconds = [verb isEqualToString:@"wait"] ? rest.doubleValue : 1;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{ [self doSteps:steps from:i + 1]; });
}

- (void)openPage:(NSString*)name {
    if ([name isEqualToString:@"details"] || [name isEqualToString:@"layers"]) self.page = VIaPageSupport;
    if ([name isEqualToString:@"details"]) [_setup openDetails];
    if ([name isEqualToString:@"layers"]) [_setup openLayers];
    const BOOL menu = [name isEqualToString:@"menu"];
    if (!menu && ![name isEqualToString:@"game"]) return;
    VIaGameViewController* screen = [VIaGameViewController new];
    screen.modalPresentationStyle = UIModalPresentationFullScreen;
    [self presentViewController:screen animated:NO completion:^{
        if (menu) [screen openMenu];
    }];
}

- (void)scrollBy:(double)points orToCard:(NSString*)title {
    VIaPageViewController* page = (VIaPageViewController*)(self.presentedViewController ?: _shown);
    if (![page isKindOfClass:VIaPageViewController.class]) return;
    UIScrollView* sv = page.scroll;
    [sv layoutIfNeeded];
    const CGFloat top = sv.adjustedContentInset.top;
    const CGFloat last = MAX(-top, sv.contentSize.height - sv.bounds.size.height + sv.adjustedContentInset.bottom);  // the largest offset that still shows content
    CGFloat y = points;
    for (UIView* v in page.content.arrangedSubviews)
        if ([v isKindOfClass:VIaCardView.class] && [((VIaCardView*)v).title isEqualToString:title]) y = [v convertRect:v.bounds toView:sv].origin.y - top - 8;
    [sv setContentOffset:CGPointMake(0, MIN(MAX(y, -top), last)) animated:NO];
}
#endif

@end
