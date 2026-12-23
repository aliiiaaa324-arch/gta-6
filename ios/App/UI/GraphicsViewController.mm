#import "GraphicsViewController.h"

#import "Components.h"
#import "DeviceInfo.h"
#import "Settings.h"
#import "Theme.h"

@implementation VIaGraphicsViewController {
    UILabel* _scaleLabel;
    UILabel* _resolution;
    UILabel* _thermal;
    NSTimer* _timer;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [self rebuild];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    _timer = [NSTimer scheduledTimerWithTimeInterval:2 target:self selector:@selector(refreshLive) userInfo:nil repeats:YES];
    [self refreshLive];
}
- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_timer invalidate];
}

static UISegmentedControl* Segment(NSArray* items, NSInteger selected) {
    UISegmentedControl* s = [[UISegmentedControl alloc] initWithItems:items];
    s.selectedSegmentIndex = selected;
    s.selectedSegmentTintColor = VIaTheme.accentA;
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : UIColor.whiteColor,
                                NSFontAttributeName : [VIaTheme font:14 weight:UIFontWeightSemibold]}
                     forState:UIControlStateNormal];
    return s;
}

- (void)rebuild {
    [self resetContentWithTitle:@"Graphics" subtitle:@"Frame rate, resolution, overlay" logo:NO];
    UIStackView* c = self.content;
    VIaSettings* s = VIaSettings.shared;

    VIaCardView* fps = [[VIaCardView alloc] initWithTitle:@"Frame rate limit" symbol:@"speedometer"];
    UISegmentedControl* fs = Segment(@[ @"30 FPS", @"60 FPS", @"Max" ], s.targetFPS == 0 ? 2 : s.targetFPS >= 60 ? 1 : 0);
    [fs addTarget:self action:@selector(fpsChanged:) forControlEvents:UIControlEventValueChanged];
    [fps.stack addArrangedSubview:fs];
    [fps.stack addArrangedSubview:[VIaRows caption:[NSString stringWithFormat:@"Max shows every frame as soon as it is ready, up to this display's %ld Hz. 30 FPS spaces frames evenly and keeps the phone cooler. None of them makes a slow frame faster.",
                                                    (long)UIScreen.mainScreen.maximumFramesPerSecond]]];
    [c addArrangedSubview:fps];

    VIaCardView* res = [[VIaCardView alloc] initWithTitle:@"Resolution" symbol:@"viewfinder"];
    _scaleLabel = [UILabel new];
    _scaleLabel.font = [VIaTheme font:28 weight:UIFontWeightHeavy];
    _scaleLabel.textColor = VIaTheme.textPrimary;
    _resolution = [VIaRows caption:@""];
    UISlider* sl = [UISlider new];
    sl.minimumValue = 0.5;
    sl.maximumValue = 1.0;
    sl.value = s.renderScale;
    sl.minimumTrackTintColor = VIaTheme.accentB;
    [sl addTarget:self action:@selector(scaleChanged:) forControlEvents:UIControlEventValueChanged];
    [res.stack addArrangedSubview:_scaleLabel];
    [res.stack addArrangedSubview:sl];
    [res.stack addArrangedSubview:_resolution];
    [c addArrangedSubview:res];
    [self updateScaleLabels];

    VIaCardView* hud = [[VIaCardView alloc] initWithTitle:@"Stats overlay" symbol:@"chart.bar.fill"];
    UISegmentedControl* hs = Segment(@[ @"Off", @"FPS", @"Full" ], s.hudMode);
    [hs addTarget:self action:@selector(hudChanged:) forControlEvents:UIControlEventValueChanged];
    [hud.stack addArrangedSubview:hs];
    [hud.stack addArrangedSubview:[VIaRows caption:@"Full adds memory use and thermal state, measured on this device while the game screen is open. For a second reading that does not come from this app, Apple documents Settings, Developer, Graphics HUD, Show Graphics HUD: it shows the average frame rate, GPU time and frame interval of the app's Metal layer, and the Developer section needs an app installed with a development provisioning profile (JIT needs one anyway). Not tried with this app yet."]];
    [c addArrangedSubview:hud];

    VIaCardView* pow = [[VIaCardView alloc] initWithTitle:@"Power" symbol:@"bolt.fill"];
    UILabel* l = [UILabel new];
    l.text = @"Keep screen awake while playing";
    l.font = [VIaTheme font:16 weight:UIFontWeightMedium];
    l.textColor = VIaTheme.textPrimary;
    l.numberOfLines = 0;
    UISwitch* sw = [UISwitch new];
    sw.on = s.keepAwake;
    sw.onTintColor = VIaTheme.accentA;
    [sw addTarget:self action:@selector(awakeChanged:) forControlEvents:UIControlEventValueChanged];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[ l, sw ]];
    row.alignment = UIStackViewAlignmentCenter;
    [pow.stack addArrangedSubview:row];
    [pow.stack addArrangedSubview:[VIaRows separator]];
    _thermal = [UILabel new];
    _thermal.numberOfLines = 0;
    _thermal.font = [VIaTheme font:15 weight:UIFontWeightSemibold];
    [pow.stack addArrangedSubview:_thermal];
    [c addArrangedSubview:pow];

    [c addArrangedSubview:[VIaRows caption:@"These values are stored on the device and passed to the engine as PORTBETA_TARGET_FPS, PORTBETA_RENDER_SCALE and PORTBETA_HUD when it starts. The engine reads the overlay setting and the frame rate: with 30 or 60 the frame pacer never lets the title start more frames a second than that, and a title that asks for fewer keeps its own rate; with Max (LEONIDA_PRESENT_UNCAP) the title never waits for the display. The title still picks its own resolution, so the resolution here changes nothing yet."]];
}

- (void)updateScaleLabels {
    const double r = VIaSettings.shared.renderScale;
    const CGSize px = [VIaDeviceInfo nativePixelSize];
    _scaleLabel.text = [NSString stringWithFormat:@"%.0f%%", r * 100];
    // The game runs in landscape: width is the long side.
    _resolution.text = [NSString stringWithFormat:@"Internal size %.0f x %.0f of the screen's %.0f x %.0f", floor(px.height * r), floor(px.width * r), px.height, px.width];
}

- (void)refreshLive {
    const NSInteger lvl = [VIaDeviceInfo thermalLevel];
    NSString* text = [NSString stringWithFormat:@"Thermal state: %@%@", [VIaDeviceInfo thermalStateName],
                                                [VIaDeviceInfo lowPowerMode] ? @"  ·  Low Power Mode is on" : @""];
    _thermal.text = text;
    _thermal.textColor = lvl == 0 ? VIaTheme.ok : (lvl == 1 ? VIaTheme.warn : VIaTheme.bad);
}

- (void)fpsChanged:(UISegmentedControl*)s { VIaSettings.shared.targetFPS = s.selectedSegmentIndex == 2 ? 0 : s.selectedSegmentIndex == 1 ? 60 : 30; }
- (void)scaleChanged:(UISlider*)s {
    VIaSettings.shared.renderScale = round(s.value * 20.0) / 20.0;
    [self updateScaleLabels];
}
- (void)hudChanged:(UISegmentedControl*)s { VIaSettings.shared.hudMode = (VIaHudMode)s.selectedSegmentIndex; }
- (void)awakeChanged:(UISwitch*)s { VIaSettings.shared.keepAwake = s.on; }
@end
