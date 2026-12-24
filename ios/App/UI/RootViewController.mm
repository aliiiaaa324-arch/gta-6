#import "RootViewController.h"

#import "CodeDesk.h"
#import "CodePageViewController.h"
#import "CodeViewController.h"
#import "Components.h"
#import "Console.h"
#import "ControlsViewController.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "Game.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "PageViewController.h"
#import "PlayViewController.h"
#import "SettingsViewController.h"
#import "Setup.h"
#import "SetupViewController.h"

using via::app::Check;

enum Page : NSUInteger { kPlay, kSetup, kSettings, kControls, kCode };

@implementation VIaRootViewController {
    VIaPlayViewController* _play;
    VIaSetupViewController* _setup;
    VIaSettingsViewController* _settings;
    VIaControlsViewController* _controls;
    VIaCodePageViewController* _code;
}

static UIViewController* Tab(UIViewController* vc, NSString* title, NSString* symbol) {
    vc.tabBarItem = [[UITabBarItem alloc] initWithTitle:title image:[UIImage systemImageNamed:symbol] selectedImage:nil];
    return vc;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _play = [VIaPlayViewController new];
    _setup = [VIaSetupViewController new];
    _settings = [VIaSettingsViewController new];
    _controls = [VIaControlsViewController new];
    _code = [VIaCodePageViewController new];
    Tab(_play, @"Play", @"play.fill");
    Tab(_setup, @"Setup", @"checklist");
    Tab(_settings, @"Settings", @"slider.horizontal.3");
    Tab(_controls, @"Controls", @"gamecontroller.fill");
    Tab(_code, @"Code", @"chevron.left.forwardslash.chevron.right");
    [self showPages];
    UITabBarAppearance* a = [UITabBarAppearance new];
    [a configureWithOpaqueBackground];
    a.backgroundColor = [VIaTheme hex:0x0F1320 alpha:1];
    a.shadowColor = VIaTheme.stroke;
    for (UITabBarItemAppearance* item in @[ a.stackedLayoutAppearance, a.inlineLayoutAppearance, a.compactInlineLayoutAppearance ]) {
        item.normal.iconColor = VIaTheme.textSecondary;
        item.normal.titleTextAttributes = @{NSForegroundColorAttributeName : VIaTheme.textSecondary};
        item.selected.iconColor = VIaTheme.accentB;
        item.selected.titleTextAttributes = @{NSForegroundColorAttributeName : VIaTheme.accentB};
    }
    self.tabBar.standardAppearance = a;
    self.tabBar.scrollEdgeAppearance = a;
    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self selector:@selector(showPages) name:VIaConsoleDidChange object:nil];
    for (NSNotificationName name in @[ VIaSetupDidChange, UIApplicationDidBecomeActiveNotification ]) [center addObserver:self selector:@selector(showBadge) name:name object:nil];
    [self showBadge];
    [VIaLog add:@"GTA VI Port started"];
}

// VIaConsole.state is always off in the normal build.
- (void)showPages {
    const BOOL code = VIaConsole.state != VIaConsoleOff;
    if (self.viewControllers.count == (code ? 5 : 4)) return;
    const BOOL was_on_code = self.selectedViewController == _code;
    NSArray* pages = @[ _play, _setup, _settings, _controls ];
    self.viewControllers = code ? [pages arrayByAddingObject:_code] : pages;
    if (was_on_code) self.selectedIndex = kSettings;  // where the menu is brought back
}

- (void)showBadge {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const size_t open = count_of(checks, Check::State::Problem) + count_of(checks, Check::State::ToDo);
    _setup.tabBarItem.badgeValue = open ? [NSString stringWithFormat:@"%zu", open] : nil;
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
#if TARGET_OS_SIMULATOR
    static dispatch_once_t once;
    dispatch_once(&once, ^{ [self followLaunchArguments]; });
#endif
}

#if TARGET_OS_SIMULATOR
// For the screenshot run:
//   -via-fixture PATH          a game folder opened as if it had been picked
//   -via-import-archive PATH   a ZIP or RAR taken through the real import
//   -via-tab N                 the page: 0 Play, 1 Setup, 2 Settings, 3 Controls, 4 Code
//   -via-page NAME             over it: quick, details, layers, game, menu (the menu over the game screen)
//   -via-edit 1                the layout editor of the Controls page
//   -via-demo-pad 1            a labelled SIMULATED DualSense: the Simulator cannot attach a controller
//   -via-jit-standin 1         the code memory prepared as a phone with TXM has it, minus the debugger
//   -via-selftest 1            the engine test
//   -via-play 1                the Play button pressed once it starts the game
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
    if (NSString* archive = [d stringForKey:@"via-import-archive"]; archive.length) [VIaGame.shared importArchiveAtPath:archive from:_play];
    if ([d objectForKey:@"via-tab"]) self.selectedIndex = static_cast<NSUInteger>([d integerForKey:@"via-tab"]);
    if ([d boolForKey:@"via-edit"]) {
        self.selectedIndex = kControls;
        [_controls.view layoutIfNeeded];
        dispatch_async(dispatch_get_main_queue(), ^{ [self->_controls setEditingLayout:YES]; });
    }
    if ([d boolForKey:@"via-jit-standin"]) [VIaSetup.shared fix:Check::Fix::EnableJit from:_setup];
    if ([d boolForKey:@"via-selftest"]) [VIaSetup.shared fix:Check::Fix::TestEngine from:_setup];
    if ([d boolForKey:@"via-ask-developer-code"]) [VIaDeveloperMode requestUnlockInWindow:self.view.window];
    [self openPage:[d stringForKey:@"via-page"]];
    if ([d boolForKey:@"via-play"]) {
        self.selectedIndex = kPlay;
        [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer* timer) {
            if (!via::app::play_step([VIaSetup.shared checks]).starts_game) return;
            [timer invalidate];
            [self->_play.play sendActionsForControlEvents:UIControlEventTouchUpInside];
        }];
    }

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
    if ([name isEqualToString:@"quick"]) [_play changeQuickOptions];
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
    VIaPageViewController* page = (VIaPageViewController*)(self.presentedViewController ?: self.selectedViewController);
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
