#import "GameViewController.h"

#import <GameController/GameController.h>

#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GameMenu.h"
#import "LogBuffer.h"
#import "MetalHud.h"
#import "PadHub.h"
#import "PerformancePanel.h"
#include "PadProfile.h"
#include <gta6rt_hud/stats.h>
#import "Settings.h"
#import "Theme.h"

#include "HeatRule.h"

@implementation VIaGameViewController {
    VIaMetalSurface* _surface;
    VIaTouchControlsView* _pad;
    UILabel* _hud;
    UIButton* _menu;
    VIaPerformancePanel* _performance;
    CADisplayLink* _demoFrames;
    NSTimer* _timer;
    via::app::HeatRule _heat;
    BOOL _engineRunning;
    BOOL _onScreen;
}

// The on-screen controls' state as GameInput's gamepad (the mapping is PadProfile's, unit tested).
static void PushTouchState(const via::app::TouchState& t) {
    if (!gta6rt_gameinput_touch_state) return;
    const via::app::PadState g = via::app::pad_state_from_touch(t);
    gta6rt_gameinput_touch_state(g.buttons, g.lt, g.rt, g.lx, g.ly, g.rx, g.ry);
}

- (VIaMetalSurface*)surface { return _surface; }
- (VIaTouchControlsView*)pad { return _pad; }

- (void)loadView {
    _surface = [[VIaMetalSurface alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = _surface;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    _pad = [VIaTouchControlsView new];
    _pad.translatesAutoresizingMaskIntoConstraints = NO;
    _pad.onChange = ^(const via::app::TouchState& s) { PushTouchState(s); };
    __weak VIaGameViewController* weak = self;
    _pad.openMenu = ^{ [weak openMenu]; };
    [self.view addSubview:_pad];

    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.image = [UIImage systemImageNamed:@"line.3.horizontal"
                      withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:16 weight:UIImageSymbolWeightBold]];
    c.baseForegroundColor = UIColor.whiteColor;
    _menu = [UIButton buttonWithConfiguration:c primaryAction:nil];
    _menu.accessibilityLabel = @"Menu";
    _menu.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
    _menu.layer.cornerRadius = 18;
    _menu.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addTarget:self action:@selector(openMenu) forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:_menu];

    _hud = [UILabel new];
    _hud.font = [VIaTheme mono:12];
    _hud.textColor = [UIColor colorWithWhite:1 alpha:0.85];
    _hud.textAlignment = NSTextAlignmentRight;
    _hud.numberOfLines = 0;
    _hud.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_hud];
    _performance = [VIaPerformancePanel new];
    _performance.surface = (CAMetalLayer*)_surface.layer;
    [VIaMetalHud followOn:_surface.metalLayer];
    [self.view addSubview:_performance];
#if TARGET_OS_SIMULATOR
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"via-demo-frames"]) {  // the screen's own rate, to look at the panel without a game
        _demoFrames = [CADisplayLink displayLinkWithTarget:self selector:@selector(demoFrame)];
        _demoFrames.preferredFrameRateRange = CAFrameRateRangeMake(30, 30, 30);
        [_demoFrames addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    }
#endif

    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [_pad.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
        [_pad.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
        [_pad.topAnchor constraintEqualToAnchor:self.view.topAnchor],
        [_pad.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
        // Top right: the menu button while the on-screen ones are away, and what the game waits for.
        [_menu.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-12],
        [_menu.topAnchor constraintEqualToAnchor:g.topAnchor constant:8],
        [_menu.widthAnchor constraintEqualToConstant:36],
        [_menu.heightAnchor constraintEqualToConstant:36],
        [_hud.trailingAnchor constraintEqualToAnchor:_menu.leadingAnchor constant:-10],
        [_hud.topAnchor constraintEqualToAnchor:g.topAnchor constant:10],
    ]];
    [VIaPadHub.shared start];
    [self refreshPadVisibility];
    // A DualSense, DualShock 4, Xbox or MFi gamepad replaces the touch controls (the hub counts gamepads only: a Siri Remote does not).
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(refreshPadVisibility) name:VIaPadHubDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self.view layoutIfNeeded];
    [_pad reloadFromSettings];
    [VIaDeviceInfo keepAwake:[VIaSettings.shared valueOf:"awake"] == "on" for:@"game"];
    [self tick];
    _timer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick) userInfo:nil repeats:YES];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    _onScreen = NO;
    _performance.shown = NO;
    [_demoFrames invalidate];
    [self routeTouch];
    [VIaDeviceInfo keepAwake:NO for:@"game"];
    [_timer invalidate];
    _timer = nil;
}

- (void)refreshPadVisibility {
    const BOOL hardware = VIaPadHub.shared.primary != nil;
    _pad.hidden = !VIaSettings.shared.touchControlsEnabled || hardware;
    _menu.hidden = !_pad.hidden;  // they have their own
    _performance.amongButtons = !_pad.hidden;
    [self routeTouch];
}

// The touch controls are a gamepad of the engine only while they are on screen and in use: a hardware pad replaces them
// (the title must not see both), and a game screen that is gone must not leave a pad connected.
- (void)routeTouch {
    if (!gta6rt_gameinput_touch_enable) return;  // launcher-only build: no engine
    const BOOL on = _onScreen && !_pad.hidden;
    gta6rt_gameinput_touch_enable(on ? 1 : 0);
    if (on) PushTouchState(_pad.state);
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    _onScreen = YES;
    _performance.shown = YES;
    [self routeTouch];
}

- (void)engineStarting {
    _engineRunning = YES;
    _surface.externallyDriven = YES;  // the engine's swapchain sets the layer's drawable size from here on
}

- (void)demoFrame { gta6rt_hud_note_present(); }

- (void)tick {
    if (_engineRunning && gta6rt_title_least_step) gta6rt_title_least_step(_heat.step(static_cast<int>(VIaDeviceInfo.thermalLevel), CACurrentMediaTime()));
    NSString* text = _engineRunning ? nil : @"No game is running";
    // Why the picture stands still, or what is missing in it.
    if (const int waiting = _engineRunning && gta6rt_d3d12_metal_shaders_waiting ? gta6rt_d3d12_metal_shaders_waiting() : 0)
        text = [NSString stringWithFormat:@"Preparing %d shader%@", waiting, waiting == 1 ? @"" : @"s"];
    _hud.hidden = !text;
    _hud.text = text;
}

- (void)openMenu {
    VIaGameMenu* menu = [VIaGameMenu new];
    menu.gameRuns = _engineRunning;
    __weak VIaGameViewController* weak = self;
    menu.controlsChanged = ^{
        [weak.pad reloadFromSettings];
        [weak refreshPadVisibility];
    };
    menu.leave = ^{ [weak dismissViewControllerAnimated:YES completion:nil]; };
    [self presentViewController:menu animated:YES completion:nil];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end
