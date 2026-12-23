#import "RootViewController.h"

#import "Components.h"
#import "ControlsViewController.h"
#import "DeveloperMode.h"
#import "DiagnosticsViewController.h"
#import "EngineBridge.h"
#import "GraphicsViewController.h"
#import "LayersViewController.h"
#import "LibraryViewController.h"
#import "LogBuffer.h"
#import "PageViewController.h"
#import "Theme.h"

@implementation VIaRootViewController {
    VIaLibraryViewController* _library;
    VIaControlsViewController* _controls;
    VIaDiagnosticsViewController* _diagnostics;
}

static UIViewController* Tab(UIViewController* vc, NSString* title, NSString* symbol) {
    vc.tabBarItem = [[UITabBarItem alloc] initWithTitle:title image:[UIImage systemImageNamed:symbol] selectedImage:nil];
    return vc;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _library = [VIaLibraryViewController new];
    _controls = [VIaControlsViewController new];
    _diagnostics = [VIaDiagnosticsViewController new];
    __weak VIaLibraryViewController* library = _library;
    _diagnostics.gameFacts = ^NSDictionary<NSString*, id>* { return [library gameFacts] ?: @{}; };  // for the developer checks
    self.viewControllers = @[
        Tab(_library, @"Library", @"square.grid.2x2.fill"),
        Tab(_controls, @"Controls", @"gamecontroller.fill"),
        Tab([VIaGraphicsViewController new], @"Graphics", @"slider.horizontal.3"),
        Tab(_diagnostics, @"Device", @"cpu.fill"),
        Tab([VIaLayersViewController new], @"Layers", @"square.stack.3d.down.right.fill"),
    ];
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
    [VIaLog add:@"GTA VI Port started"];
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
#if TARGET_OS_SIMULATOR
    // Simulator-only hooks for the screenshot run: -via-tab N, -via-fixture PATH, -via-import-archive PATH, -via-edit 1, -via-game 1, -via-scroll POINTS,
    // -via-scroll-card TITLE (the page scrolled to the card with that title),
    // -via-demo-pad 1 (a labelled SIMULATED DualSense on the Controls tab: the Simulator cannot attach a controller),
    // -via-selftest 1 (the Device tab, and the engine self-test started on it, when the engine is part of the build),
    // -via-jit-standin 1 (the Device tab, with the code memory prepared as a phone with TXM has it, minus the debugger: two mappings),
    // -via-developer 1 (developer options on for this launch only: the Device tab then has its Developer card; only the DEVELOPER build
    // (Info.plist VIADeveloperBuild) reacts to this and to the two hooks below: the normal build ignores all three),
    // -via-devtests 1 (the internal tests opened over the tabs and run in full; the scroll hooks then apply to that page once the run
    // has ended), -via-devtests 2 (the same page opened without a run: it shows the results the last run stored),
    // -via-ask-developer-code 1 (the question for the developer code, as seven taps on the Library title bring it up; CI has no code),
    // -via-play 1 (the Library's Play button, tapped as soon as the folder and the code memory are ready).
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
        NSString* fixture = [d stringForKey:@"via-fixture"];
        if (fixture.length) [_library adoptFolderAtPath:fixture];
        NSString* archive = [d stringForKey:@"via-import-archive"];  // -via-import-archive PATH: a ZIP or RAR imported through the real flow
        if (archive.length) [_library importArchiveAtPaths:@[ archive ] autoConfirm:YES];
        if ([d objectForKey:@"via-tab"]) self.selectedIndex = [d integerForKey:@"via-tab"];
        if ([d boolForKey:@"via-edit"]) {
            self.selectedIndex = 1;
            [_controls setEditingLayout:YES];
        }
        if ([d boolForKey:@"via-game"]) [_library presentGameScreen];
        if ([d boolForKey:@"via-jit-standin"]) {
            self.selectedIndex = 3;
            [_diagnostics prepareJitForScreenshot];
        }
        if ([d boolForKey:@"via-selftest"]) {
            self.selectedIndex = 3;
            [_diagnostics runEngineSelfTest];
        }
        if ([d boolForKey:@"via-play"]) {
            self.selectedIndex = 0;
            [NSTimer scheduledTimerWithTimeInterval:0.5 repeats:YES block:^(NSTimer* timer) {
                if (![VIaEngineBridge jitAvailable]) return;
                for (UIView* v in self->_library.content.arrangedSubviews) {
                    if (![v isKindOfClass:VIaGradientButton.class] || ![((UIButton*)v).configuration.title isEqualToString:@"Play"]) continue;
                    if (!((UIButton*)v).enabled) return;
                    [timer invalidate];
                    [(UIButton*)v sendActionsForControlEvents:UIControlEventTouchUpInside];
                    return;
                }
            }];
        }
        // -via-scroll POINTS: the page on top, scrolled down by POINTS (clamped to the end of the page, so 99999 is all the way down; a negative
        // number cannot be passed on the command line: the defaults parser takes "-1" for the name of another argument, and the screenshot
        // called "device-bottom" showed the top of the page until it was given 99999).
        // -via-scroll-card TITLE: scrolled so that the card with that title (VIaCardView.title) is at the top. No guessing of offsets.
        const double scroll = [d doubleForKey:@"via-scroll"];
        NSString* const card = [d stringForKey:@"via-scroll-card"];
        void (^scrollPage)(void) = ^{
            UIViewController* vc = self.presentedViewController ?: self.selectedViewController;
            if (![vc isKindOfClass:VIaPageViewController.class]) return;
            VIaPageViewController* page = (VIaPageViewController*)vc;
            UIScrollView* sv = page.scroll;
            [sv layoutIfNeeded];
            const CGFloat top = sv.adjustedContentInset.top, bottom = sv.adjustedContentInset.bottom;
            const CGFloat last = MAX(-top, sv.contentSize.height - sv.bounds.size.height + bottom);  // the largest offset that still shows content
            CGFloat y = scroll;
            if (scroll < 0) y = last;
            for (UIView* v in page.content.arrangedSubviews) {
                if (![v isKindOfClass:VIaCardView.class] || ![((VIaCardView*)v).title isEqualToString:card]) continue;
                y = [v convertRect:v.bounds toView:sv].origin.y - top - 8;
                break;
            }
            [sv setContentOffset:CGPointMake(0, MIN(MAX(y, -top), last)) animated:NO];
        };
        auto scrollAfter = [scrollPage, scroll, card](double seconds) {
            if (scroll == 0 && !card.length) return;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), scrollPage);
        };
        if ([d boolForKey:@"via-ask-developer-code"]) [VIaDeveloperMode requestUnlockInWindow:self.view.window];
        const NSInteger devtests = [d integerForKey:@"via-devtests"];
        if (devtests == 1) {
            self.selectedIndex = 3;
            [_diagnostics openDeveloperTestsRunning:YES done:^{ scrollAfter(0.6); }];
        } else if (devtests == 2) {
            self.selectedIndex = 3;
            [_diagnostics openDeveloperTestsRunning:NO done:nil];
            scrollAfter(1.5);
        } else {
            scrollAfter(1.5);
        }
    });
#endif
}
@end
