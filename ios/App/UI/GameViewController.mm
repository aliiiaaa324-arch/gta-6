#import "GameViewController.h"

#import <GameController/GameController.h>

#import "Components.h"
#import "DeviceInfo.h"
#import "LogBuffer.h"
#import "Settings.h"
#import "Theme.h"

@implementation VIaGameViewController {
    VIaMetalSurface* _surface;
    VIaTouchControlsView* _pad;
    UILabel* _hud;
    UIButton* _pause;
    NSTimer* _timer;
    BOOL _engineRunning;
    NSDate* _started;
}

- (VIaMetalSurface*)surface { return _surface; }
- (VIaTouchControlsView*)pad { return _pad; }

- (void)loadView {
    _surface = [[VIaMetalSurface alloc] initWithFrame:UIScreen.mainScreen.bounds];
    _surface.renderScale = VIaSettings.shared.renderScale;
    self.view = _surface;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    _pad = [VIaTouchControlsView new];
    _pad.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_pad];

    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.image = [UIImage systemImageNamed:@"pause.fill"
                      withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:16 weight:UIImageSymbolWeightBold]];
    c.baseForegroundColor = UIColor.whiteColor;
    _pause = [UIButton buttonWithConfiguration:c primaryAction:nil];
    _pause.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
    _pause.layer.cornerRadius = 18;
    _pause.translatesAutoresizingMaskIntoConstraints = NO;
    [_pause addTarget:self action:@selector(pauseTapped) forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:_pause];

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
        [_pause.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:12],
        [_pause.topAnchor constraintEqualToAnchor:g.topAnchor constant:8],
        [_pause.widthAnchor constraintEqualToConstant:36],
        [_pause.heightAnchor constraintEqualToConstant:36],
        [_hud.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-14],
        [_hud.topAnchor constraintEqualToAnchor:g.topAnchor constant:10],
    ]];
    [self refreshPadVisibility];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(refreshPadVisibility)
                                               name:GCControllerDidConnectNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(refreshPadVisibility)
                                               name:GCControllerDidDisconnectNotification object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self.view layoutIfNeeded];
    [_pad reloadFromSettings];
    _started = NSDate.date;
    UIApplication.sharedApplication.idleTimerDisabled = VIaSettings.shared.keepAwake;
    [self tick];
    _timer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(tick) userInfo:nil repeats:YES];
    // Landscape for the game.
    UIWindowScene* scene = self.view.window.windowScene;
    [scene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                    initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscape]
                                   errorHandler:nil];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_timer invalidate];
    _timer = nil;
    UIWindowScene* scene = self.view.window.windowScene ?: (UIWindowScene*)UIApplication.sharedApplication.connectedScenes.anyObject;
    [scene requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc]
                                                    initWithInterfaceOrientations:UIInterfaceOrientationMaskPortrait]
                                   errorHandler:nil];
}

- (void)refreshPadVisibility {
    const BOOL hardware = GCController.controllers.count > 0;
    _pad.hidden = !VIaSettings.shared.touchControlsEnabled || hardware;
}

- (void)engineStarting {
    _engineRunning = YES;
}

- (void)tick {
    const VIaHudMode mode = VIaSettings.shared.hudMode;
    _hud.hidden = mode == VIaHudOff;
    if (mode == VIaHudOff) return;
    NSMutableString* t = [NSMutableString new];
    [t appendFormat:@"fps: n/a (%@)", _engineRunning ? @"engine starting" : @"no title running"];
    if (mode == VIaHudFull) {
        [t appendFormat:@"\nmem %.0f MB  ·  avail %.0f MB", [VIaDeviceInfo residentMemory] / 1e6, [VIaDeviceInfo availableMemory] / 1e6];
        [t appendFormat:@"\nthermal %@%@", [VIaDeviceInfo thermalStateName], [VIaDeviceInfo lowPowerMode] ? @"  ·  low power" : @""];
        [t appendFormat:@"\ntarget %ld fps  ·  scale %.0f%%", (long)VIaSettings.shared.targetFPS, VIaSettings.shared.renderScale * 100];
    }
    _hud.text = t;
}

- (void)pauseTapped {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Paused" message:nil
                                                        preferredStyle:UIAlertControllerStyleActionSheet];
    [a addAction:[UIAlertAction actionWithTitle:@"Resume" style:UIAlertActionStyleDefault handler:nil]];
    const BOOL on = VIaSettings.shared.touchControlsEnabled;
    [a addAction:[UIAlertAction actionWithTitle:on ? @"Hide touch controls" : @"Show touch controls"
                                          style:UIAlertActionStyleDefault
                                        handler:^(UIAlertAction*) {
        VIaSettings.shared.touchControlsEnabled = !on;
        [self refreshPadVisibility];
    }]];
    if (!_engineRunning)
        [a addAction:[UIAlertAction actionWithTitle:@"Close game screen" style:UIAlertActionStyleDestructive
                                            handler:^(UIAlertAction*) { [self dismissViewControllerAnimated:YES completion:nil]; }]];
    a.popoverPresentationController.sourceView = _pause;
    [self presentViewController:a animated:YES completion:nil];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end
