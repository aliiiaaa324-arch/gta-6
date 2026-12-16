#import "RootViewController.h"

#import "ControlsViewController.h"
#import "DiagnosticsViewController.h"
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
    // Simulator-only hooks for the screenshot run: -via-tab N, -via-fixture PATH, -via-edit 1, -via-game 1, -via-scroll POINTS,
    // -via-demo-pad 1 (a labelled SIMULATED DualSense on the Controls tab: the Simulator cannot attach a controller),
    // -via-selftest 1 (the Device tab, and the engine self-test started on it, when the engine is part of the build).
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
        NSString* fixture = [d stringForKey:@"via-fixture"];
        if (fixture.length) [_library adoptFolderAtPath:fixture];
        if ([d objectForKey:@"via-tab"]) self.selectedIndex = [d integerForKey:@"via-tab"];
        if ([d boolForKey:@"via-edit"]) {
            self.selectedIndex = 1;
            [_controls setEditingLayout:YES];
        }
        if ([d boolForKey:@"via-game"]) [_library presentGameScreen];
        if ([d boolForKey:@"via-selftest"]) {
            self.selectedIndex = 3;
            [_diagnostics runEngineSelfTest];
        }
        const double scroll = [d doubleForKey:@"via-scroll"];  // -via-scroll POINTS: the selected tab, scrolled down
        if (scroll > 0)
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(1.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
                UIViewController* vc = self.selectedViewController;
                if ([vc isKindOfClass:VIaPageViewController.class])
                    [((VIaPageViewController*)vc).scroll setContentOffset:CGPointMake(0, scroll) animated:NO];
            });
    });
#endif
}
@end
