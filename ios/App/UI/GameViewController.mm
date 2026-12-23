#import "GameViewController.h"

#import <GameController/GameController.h>

#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GameMenu.h"
#import "LogBuffer.h"
#import "PadHub.h"
#include "PadProfile.h"
#import "Settings.h"
#import "Theme.h"

@implementation VIaGameViewController {
    VIaMetalSurface* _surface;
    VIaTouchControlsView* _pad;
    UILabel* _hud;
    UIButton* _menu;
    NSTimer* _timer;
    BOOL _engineRunning;
    BOOL _onScreen;
}

// The on-screen controls' state as GameInput's gamepad (the mapping is PadProfile's, unit tested).
static void PushTouchState(VIaPadState s) {
    if (!gta6rt_gameinput_touch_state) return;
    via::app::TouchState t;
    t.buttons = s.buttons, t.lx = s.lx, t.ly = s.ly, t.rx = s.rx, t.ry = s.ry, t.lt = s.lt, t.rt = s.rt;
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
    _pad.onChange = ^(VIaPadState s) { PushTouchState(s); };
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

    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [_pad.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:12],
        [_pad.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-12],
        [_pad.topAnchor constraintEqualToAnchor:g.topAnchor constant:44],
        [_pad.bottomAnchor constraintEqualToAnchor:g.bottomAnchor constant:-8],
        // Top right: the menu button, and this screen's own readout to its left. The top left belongs to the engine's overlay
        // (hud/src/hud_ios.mm puts its label in this view at the safe area's top left).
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
    // Landscape for the game.
    UIWindowScene* scene = self.view.window.windowScene;
    [scene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                    initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape]
                                   errorHandler:^(NSError* e) { [VIaLog warn:@"iOS did not turn the screen: %@", e.localizedDescription]; }];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    _onScreen = NO;
    [self routeTouch];
    [VIaDeviceInfo keepAwake:NO for:@"game"];
    [_timer invalidate];
    _timer = nil;
    UIWindowScene* scene = self.view.window.windowScene ?: (UIWindowScene*)UIApplication.sharedApplication.connectedScenes.anyObject;
    [scene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                    initWithInterfaceOrientations:UIInterfaceOrientationMaskPortrait]
                                   errorHandler:^(NSError* e) { [VIaLog warn:@"iOS did not turn the screen: %@", e.localizedDescription]; }];
}

- (void)refreshPadVisibility {
    const BOOL hardware = VIaPadHub.shared.primary != nil;
    _pad.hidden = !VIaSettings.shared.touchControlsEnabled || hardware;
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
    [self routeTouch];
}

- (void)engineStarting {
    _engineRunning = YES;
    _surface.externallyDriven = YES;  // the engine's swapchain sets the layer's drawable size from here on
}

- (void)tick {
    const std::string mode = [VIaSettings.shared valueOf:"hud"];
    NSMutableString* t = [NSMutableString new];
    // With the engine running, the frame rate is the engine's overlay (top left of this screen, drawn by the host from the title's
    // own frames). This label does not claim one: it keeps what only the app knows, the phone's memory and heat.
    if (!_engineRunning) [t appendString:@"No game is running"];
    // What is missing in the picture, or why it stands still.
    const int waiting = _engineRunning && gta6rt_d3d12_metal_shaders_waiting ? gta6rt_d3d12_metal_shaders_waiting() : 0;
    if (waiting) [t appendFormat:@"Preparing %d shader%@", waiting, waiting == 1 ? @"" : @"s"];
    if (mode == "full") {
        if (t.length) [t appendString:@"\n"];
        [t appendFormat:@"mem %.0f MB  ·  avail %.0f MB", [VIaDeviceInfo residentMemory] / 1e6, [VIaDeviceInfo availableMemory] / 1e6];
        [t appendFormat:@"\nthermal %@%@", [VIaDeviceInfo thermalStateName], [VIaDeviceInfo lowPowerMode] ? @"  ·  low power" : @""];
    }
    _hud.hidden = t.length == 0 || (mode == "off" && !waiting);
    _hud.text = t;
}

- (void)openMenu {
    VIaGameMenu* menu = [VIaGameMenu new];
    menu.gameRuns = _engineRunning;
    __weak VIaGameViewController* weak = self;
    menu.controlsChanged = ^{ [weak refreshPadVisibility]; };
    menu.leave = ^{ [weak dismissViewControllerAnimated:YES completion:nil]; };
    [self presentViewController:menu animated:YES completion:nil];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end
