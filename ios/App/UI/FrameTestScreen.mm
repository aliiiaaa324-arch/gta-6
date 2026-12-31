#import "FrameTestScreen.h"

#include <gta6rt_hud/stats.h>
#include <unistd.h>

#include <cstdio>

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "LogBuffer.h"
#import "MetalSurface.h"
#import "Setup.h"
#import "MetalHud.h"
#import "Theme.h"

#include "FrameTest.h"
#include "PerfReader.h"
#include "RunLog.h"

using via::app::FrameTest;
using via::app::ns_of;

NSNotificationName const VIaFrameTestDidChange = @"VIaFrameTestDidChange";

static NSString* const kLast = @"via.frameTest";
static constexpr double kPatience = 60;  // seconds without a picture
static constexpr int kNoPicture = 1;     // how the run log ends then: as a bad run, whose log is sent and told of at the next start

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

static UIStackView* Column(CGFloat spacing, NSArray<UIView*>* views) {
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:views];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = spacing;
    return v;
}

// Pictures of these screens in the Simulator, whose GPU cannot run the engine: the display's own rate is measured then.
static BOOL WithoutEngine() {
#if TARGET_OS_SIMULATOR
    return [NSUserDefaults.standardUserDefaults boolForKey:@"via-demo-frames"];
#else
    return NO;
#endif
}

static NSString* Heat() { return @[ @"Normal", @"Warm", @"Hot", @"Very hot" ][VIaDeviceInfo.thermalLevel]; }

static void Tell(NSString* why, UIViewController* over) {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"The frame test did not start" message:why preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [over presentViewController:a animated:YES completion:nil];
}

#pragma mark - the screen

@interface VIaFrameTestScreen : UIViewController
- (void)start;
@end

@implementation VIaFrameTestScreen {
    VIaMetalSurface* _surface;
    FrameTest _test;
    via::app::PerfReader _reader;
    via::app::PerfMeter _meter;  // for the rate on the screen
    NSTimer* _timer;
    UIView* _panel;
    UILabel *_rate, *_state;
    VIaButton* _stop;
    NSDate* _picture;  // when the last one came
    NSString* _heat;   // before the test
    BOOL _away, _over;
}

- (void)loadView {
    _surface = [[VIaMetalSurface alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = _surface;
    [VIaMetalHud followOn:_surface.metalLayer];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    _rate = [VIaRows label:@"–" size:U(12) weight:UIFontWeightBold color:VIaTheme.textPrimary];
    _rate.font = [VIaTheme heavy:U(30)];
    _state = [VIaRows label:@"Starting the engine" size:U(12) weight:UIFontWeightMedium color:VIaTheme.textLight];
    UIStackView* words = Column(U(1), @[ _rate, _state ]);
    _panel = [UIView new];
    _panel.backgroundColor = [VIaTheme.background colorWithAlphaComponent:0.8];
    _panel.layer.cornerRadius = U(14);
    [_panel addSubview:words];
    __weak VIaFrameTestScreen* weak = self;
    _stop = [VIaButton buttonWithTitle:@"Stop" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView*) { [weak finish]; }];
    for (UIView* v in @[ _panel, _stop ]) [self.view addSubview:v];
    for (UIView* v in @[ words, _panel, _stop ]) v.translatesAutoresizingMaskIntoConstraints = NO;
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [words.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor constant:U(14)], [words.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor constant:-U(14)],
        [words.topAnchor constraintEqualToAnchor:_panel.topAnchor constant:U(7)], [words.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor constant:-U(9)],
        [_panel.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:U(10)], [_panel.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor constant:-U(18)],
        [_panel.widthAnchor constraintEqualToConstant:U(190)],
        [_stop.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-U(10)], [_stop.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor],
    ]];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(leavesFront) name:UIApplicationWillResignActiveNotification object:nil];
}

- (void)start {
    _surface.externallyDriven = YES;
    _picture = [NSDate date];
    _heat = Heat();
    [VIaDeviceInfo keepAwake:YES for:@"frame test"];
    [VIaLog add:@"Frame test: starting the engine"];
    __weak VIaFrameTestScreen* weak = self;
    if (WithoutEngine()) [[CADisplayLink displayLinkWithTarget:self selector:@selector(displayFrame)] addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    else [VIaEngineBridge launchFrameTestOnLayer:(__bridge void*)_surface.metalLayer completion:^(NSString* error) { [weak engineReturned:error]; }];
    if (!_over) _timer = [NSTimer scheduledTimerWithTimeInterval:0.5 target:self selector:@selector(tick) userInfo:nil repeats:YES];
}

- (void)displayFrame { gta6rt_hud_note_present(); }
- (void)leavesFront { _away = YES; }

- (void)tick {
    FrameTest::Reading r;
    r.of = _reader.read(true);
    r.draws = __atomic_load_n(&gta6rt_hud_stats_block()->draws, __ATOMIC_RELAXED);
    r.memory = via::app::app_footprint();
    r.away = _away;
    _away = UIApplication.sharedApplication.applicationState != UIApplicationStateActive;
    _test.add(r);
    _meter.add(r.of);
    if (r.away || !r.of.frames.empty()) _picture = [NSDate date];
    if (_test.done() || -_picture.timeIntervalSinceNow > kPatience) return [self finish];
    const double left = _test.left(), rate = _meter.numbers().fps;
    if (left >= FrameTest::kWarmUp + FrameTest::kMeasured) return;  // no picture yet
    _rate.text = rate > 0 ? ns_of(via::app::rate_text(rate) + " FPS") : @"–";
    _state.text = left > FrameTest::kMeasured ? @"Warming up" : [NSString stringWithFormat:@"Measuring, %.0f s left", left];
}

// It does that only when it could not run its program. The app goes on then.
- (void)engineReturned:(NSString*)error {
    if (_over) return;
    [self end];
    UIViewController* below = self.presentingViewController;
    [below dismissViewControllerAnimated:YES completion:^{ Tell(error ?: @"The engine ended before it showed a picture. The log tells more.", below); }];
}

- (void)end {
    _over = YES;
    [_timer invalidate];
    _timer = nil;
    [VIaDeviceInfo keepAwake:NO for:@"frame test"];
}

#pragma mark - the result

- (void)finish {
    if (_over) return;
    [self end];
    _panel.hidden = _stop.hidden = YES;
    if (gta6rt_frame_limit_set) gta6rt_frame_limit_set(10);  // the scene goes on behind the card without heating the phone
    const via::app::FrameTestResult r = _test.result();
    if (!r.frames) {
        const BOOL shown = _test.left() < FrameTest::kWarmUp + FrameTest::kMeasured;
        if (!shown) [VIaLog error:@"Frame test: no picture came"];
        via::app::run_log_end(shown ? 0 : kNoPicture);
        return [self show:@[ [VIaRows row:shown ? @"Stopped before it measured" : @"No picture came" detail:shown ? @"It needs about 35 seconds." : @"The engine ran but showed nothing. Its log tells why: share it." end:nil] ]];
    }
    NSString* line = ns_of(via::app::line_of(r));
    [NSUserDefaults.standardUserDefaults setObject:line forKey:kLast];
    [VIaLog add:@"Frame test: %@", line];
    NSString* heat = Heat();
    if (![heat isEqualToString:_heat]) heat = [NSString stringWithFormat:@"%@, then %@", _heat, heat];
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    std::fprintf(stderr, "[app] frame test: %s; %d frames in %.1f s\n", via::app::line_of(r).c_str(), r.frames, r.seconds);
    for (const auto& [name, value] : rows_of(r)) {
        std::fprintf(stderr, "[app] frame test:   %s: %s\n", name.c_str(), value.c_str());
        [rows addObject:[VIaRows key:ns_of(name) value:ns_of(value)]];
    }
    std::fprintf(stderr, "[app] frame test:   Heat: %s\n", heat.UTF8String);
    via::app::run_log_end(0);
    [rows addObject:[VIaRows key:@"Heat" value:heat]];

    NSMutableAttributedString* large = [[NSMutableAttributedString alloc] initWithString:ns_of(via::app::rate_text(r.fps))
                                                                              attributes:@{NSFontAttributeName : [VIaTheme heavy:U(66)], NSForegroundColorAttributeName : VIaTheme.textPrimary}];
    [large appendAttributedString:[[NSAttributedString alloc] initWithString:@" FPS" attributes:@{NSFontAttributeName : [VIaTheme display:U(20)], NSForegroundColorAttributeName : VIaTheme.accentB}]];
    UILabel* rate = [UILabel new];
    rate.attributedText = large;
    rate.accessibilityIdentifier = @"frame-test-rate";
    UILabel* name = [UILabel new];
    name.attributedText = [VIaTheme heading:@"Frame test" size:U(15) color:VIaTheme.textPrimary];
    UIStackView* left = Column(U(2), @[ name, rate, [VIaRows caption:@"Our own scene through the whole engine, with as many draws in a picture as the game."] ]);
    UIStackView* both = [[UIStackView alloc] initWithArrangedSubviews:@[ left, Column(U(4.5), rows) ]];
    both.distribution = UIStackViewDistributionFillEqually;
    both.alignment = UIStackViewAlignmentCenter;
    both.spacing = U(26);
    [self show:@[ both, [VIaRows separator],
                  [VIaRows caption:@"This is not the game's rate. The game's light and world cost far more: about 2 FPS are expected there, about 3 with FPS Boost. That is calculated from runs on a Mac, not measured on a phone."] ]];
    [NSNotificationCenter.defaultCenter postNotificationName:VIaFrameTestDidChange object:nil];
}

- (void)show:(NSArray<UIView*>*)content {
    UIView* dim = [[UIView alloc] initWithFrame:self.view.bounds];
    dim.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    dim.backgroundColor = [UIColor colorWithWhite:0 alpha:0.5];
    [self.view addSubview:dim];
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:nil symbol:nil];
    for (UIView* v in content) [card.stack addArrangedSubview:v];
    __weak VIaFrameTestScreen* weak = self;
    UIStackView* buttons = [[UIStackView alloc] initWithArrangedSubviews:@[
        [VIaRows caption:@"The engine starts once in a launch: open the app again to play."],
        [VIaButton buttonWithTitle:@"Share log" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView* b) { [weak shareLogFrom:b]; }],
        [VIaButton buttonWithTitle:@"Close the app" symbol:nil style:VIaButtonStylePrimary tapped:^(UIView*) {
            [NSUserDefaults.standardUserDefaults synchronize];
            _exit(0);
        }],
    ]];
    buttons.spacing = U(10);
    buttons.alignment = UIStackViewAlignmentCenter;
    for (UIView* b in @[ buttons.arrangedSubviews[1], buttons.arrangedSubviews[2] ]) {
        [b setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
        [b setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    }
    [card.stack addArrangedSubview:buttons];
    card.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:card];
    [NSLayoutConstraint activateConstraints:@[
        [card.centerXAnchor constraintEqualToAnchor:self.view.centerXAnchor], [card.centerYAnchor constraintEqualToAnchor:self.view.centerYAnchor],
        [card.widthAnchor constraintEqualToConstant:U(560)],
    ]];
}

- (void)shareLogFrom:(UIView*)button {
    NSURL* copy = [[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:@"pocket-vi-frame-test.log"];
    [NSFileManager.defaultManager removeItemAtURL:copy error:nil];
    NSURL* log = [NSURL fileURLWithPath:ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation))];
    if (![NSFileManager.defaultManager copyItemAtURL:log toURL:copy error:nil]) return;
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ copy ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = button;
    [self presentViewController:a animated:YES completion:nil];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end

#pragma mark - the way to it

@implementation VIaFrameTest

static BOOL gWaits;  // for JIT

static void SetWaits(BOOL waits) {
    gWaits = waits;
    [NSNotificationCenter.defaultCenter postNotificationName:VIaFrameTestDidChange object:nil];
}

static NSString* Last() { return [NSUserDefaults.standardUserDefaults stringForKey:kLast]; }

+ (NSString*)state { return [NSString stringWithFormat:@"%d%d%@", gWaits, [VIaEngineBridge frameTestAvailable], Last()]; }

+ (UIView*)rowOn:(UIViewController*)page {
    const BOOL there = [VIaEngineBridge frameTestAvailable];
    NSString* detail = !there ? @"This build of the app has no engine in it."
                       : Last() ? [NSString stringWithFormat:@"Last time: %@. Our own scene, not the game.", Last()]
                                : @"Our own scene through the whole engine for half a minute. No game files needed.";
    __weak UIViewController* weak = page;
    VIaButton* start = [VIaButton buttonWithTitle:gWaits ? @"Waiting for JIT" : @"Start" symbol:nil style:VIaButtonStylePrimary tapped:^(UIView*) {
        if (weak) [VIaFrameTest askOver:weak];
    }];
    start.enabled = there && !gWaits;
    return [VIaRows row:@"Frame test" detail:detail end:start];
}

+ (void)askOver:(UIViewController*)page {
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Frame test"
        message:@"A small program of ours runs through the whole engine for about 35 seconds, with as many draws in a picture as the game. It needs JIT. When it is done you see the result; then close the app and open it again to play."
        preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [a addAction:[UIAlertAction actionWithTitle:@"Start" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [self startOver:page]; }]];
    [page presentViewController:a animated:YES completion:nil];
}

+ (void)startOver:(UIViewController*)page {
    if (gWaits || VIaEngineBridge.running) return;
    UIViewController* below = page.parentViewController ?: page;
    void (^show)(void) = ^{
        VIaFrameTestScreen* screen = [VIaFrameTestScreen new];
        screen.modalPresentationStyle = UIModalPresentationFullScreen;
        [below presentViewController:screen animated:YES completion:^{ [screen start]; }];
    };
    if (WithoutEngine()) return show();
    SetWaits(YES);
    [VIaSetup.shared jitThen:^(NSString* error) {
        SetWaits(NO);
        if (error) Tell(error, below);
        else show();
    }];
}

@end
