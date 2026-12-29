#import "PlayViewController.h"

#include <unistd.h>

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "JitBridge.h"
#import "PadHub.h"
#import "RootViewController.h"
#import "Saves.h"
#import "Settings.h"
#import "Setup.h"

#include "RunLog.h"

using via::app::Check;
using via::app::ns_of;
using via::app::RunLogState;

static NSString* const kHiddenRunKey = @"via.hiddenRun";  // the start time of the run whose end is not shown any more

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

static const via::app::ValueOf kChosen = [](const std::string& key) { return [VIaSettings.shared valueOf:key]; };

// One of the slanted fields along the lower side.
@interface VIaTile : UIControl
- (instancetype)initWithTitle:(NSString*)title colors:(VIaColors)colors chosen:(BOOL)chosen;
@property(nonatomic, readonly) UILabel* sub;
@property(nonatomic) CGFloat textAt;  // from its left side
@property(nonatomic) CGFloat slantLeft, slantRight;
@end
@implementation VIaTile {
    VIaColorView* _surface;
    UILabel* _title;
    UIView* _line;
}
- (instancetype)initWithTitle:(NSString*)title colors:(VIaColors)colors chosen:(BOOL)chosen {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    _surface = [[VIaColorView alloc] initWithColors:colors];
    _surface.shade = chosen ? 0.12 : 0.3;
    _title = [UILabel new];
    _title.attributedText = [VIaTheme heading:title size:U(17) color:VIaTheme.textPrimary];
    _sub = [VIaRows label:@"" size:U(11.6) weight:UIFontWeightRegular color:VIaTheme.textLight];
    _sub.numberOfLines = 1;
    _sub.lineBreakMode = NSLineBreakByTruncatingTail;
    _line = [UIView new];
    _line.backgroundColor = VIaTheme.accentA;
    _line.hidden = !chosen;
    for (UIView* v in @[ _surface, _title, _sub, _line ]) {
        v.userInteractionEnabled = NO;
        [self addSubview:v];
    }
    self.isAccessibilityElement = YES;
    self.accessibilityLabel = title;
    self.accessibilityTraits = UIAccessibilityTraitButton;
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const CGSize s = self.bounds.size;
    _surface.slantLeft = _slantLeft;
    _surface.slantRight = _slantRight;
    _surface.frame = self.bounds;
    [_surface setNeedsLayout];
    const CGFloat w = s.width - _textAt - _slantRight - U(4);
    _title.frame = CGRectMake(_textAt, U(42), w, U(25));
    _sub.frame = CGRectMake(_textAt, U(65), w, U(16));
    _line.frame = CGRectMake(_slantLeft, 0, s.width - _slantLeft, U(2.5));
}
- (void)setHighlighted:(BOOL)highlighted {
    [super setHighlighted:highlighted];
    self.alpha = highlighted ? 0.7 : 1;
}
@end

@implementation VIaPlayViewController {
    UILabel *_title, *_detail;
    UIStackView* _steps;
    VIaColorView* _panel;
    UILabel *_boostTitle, *_boostText;
    UIView *_boost, *_note;
    NSArray<VIaTile*>* _tiles;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.scroll.superview.hidden = YES;  // this page has a place for everything

    _panel = [[VIaColorView alloc] initWithColors:VIaColorsSunset];
    [self.view addSubview:_panel];
    _title = [UILabel new];
    _title.attributedText = [VIaTheme heading:@"Story mode" size:U(61.5) color:VIaTheme.textPrimary];
    _title.accessibilityIdentifier = @"headline";
    _detail = [VIaRows label:@"" size:U(13.6) weight:UIFontWeightRegular color:VIaTheme.textLight];
    _detail.numberOfLines = 3;
    _detail.adjustsFontSizeToFitWidth = YES;
    _detail.minimumScaleFactor = 0.75;
    _boostTitle = [UILabel new];
    _boostTitle.attributedText = [VIaTheme heading:@"FPS Boost" size:U(34) color:UIColor.whiteColor];
    _boostText = [VIaRows label:@"" size:U(13) weight:UIFontWeightMedium color:UIColor.whiteColor];
    for (UIView* v in @[ _title, _detail, _boostTitle, _boostText ]) [self.view addSubview:v];

    __weak VIaPlayViewController* weak = self;
    VIaTile* (^tile)(NSString*, VIaColors, void (^)(VIaRootViewController*)) = ^VIaTile*(NSString* name, VIaColors colors, void (^open)(VIaRootViewController*)) {
        VIaTile* t = [[VIaTile alloc] initWithTitle:name colors:colors chosen:NO];
        [t addAction:[UIAction actionWithHandler:^(UIAction*) {
            if (VIaRootViewController* root = weak ? [VIaRootViewController over:weak] : nil) open(root);
        }] forControlEvents:UIControlEventTouchUpInside];
        return t;
    };
    VIaTile* story = [[VIaTile alloc] initWithTitle:@"Story mode" colors:VIaColorsNeon chosen:YES];
    [story addAction:[UIAction actionWithHandler:^(UIAction*) { [weak press]; }] forControlEvents:UIControlEventTouchUpInside];
    _tiles = @[
        story,
        tile(@"Performance", VIaColorsEmber, ^(VIaRootViewController* r) { [r openSettings:@"Performance"]; }),
        tile(@"Graphics", VIaColorsViolet, ^(VIaRootViewController* r) { [r openSettings:@"Graphics"]; }),
        tile(@"Controls", VIaColorsLagoon, ^(VIaRootViewController* r) { [r openControls:@"On-screen"]; }),
        tile(@"Game files", VIaColorsPalm, ^(VIaRootViewController* r) { [r openSettings:@"Game files"]; }),
    ];
    for (VIaTile* t in _tiles) [self.view addSubview:t];

    for (NSNotificationName name in @[ VIaSetupDidChange, VIaSettingsDidChange, VIaSavesDidChange, VIaPadHubDidChange, UIApplicationDidBecomeActiveNotification,
                                       NSProcessInfoThermalStateDidChangeNotification, NSProcessInfoPowerStateDidChangeNotification ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(changed) name:name object:nil];
}

- (void)changed { dispatch_async(dispatch_get_main_queue(), ^{ [self lookNow]; }); }  // some of these come on other threads

- (void)press {
    if (_play.enabled) [_play sendActionsForControlEvents:UIControlEventTouchUpInside];
}

#pragma mark - what it shows

// How the last run ended, when that was not as it should be and the person has not put it away.
static RunLogState BadEnd() {
    const RunLogState run = via::app::run_log_state([VIaEngineBridge runLogDirectory].fileSystemRepresentation, static_cast<uint32_t>(getpid()), 0);
    using K = RunLogState::Kind;
    const bool bad = run.kind == K::EndedTheApp || ((run.kind == K::EndedByTitle || run.kind == K::Returned) && run.exit_code != 0);
    if (!bad || [ns_of(run.started) isEqualToString:[NSUserDefaults.standardUserDefaults stringForKey:kHiddenRunKey]]) return {};
    return run;
}

static NSString* PresetName() {
    if (kChosen("boost") == "on") return @"FPS Boost";
    const via::app::Preset* p = via::app::preset_in_use(kChosen);
    return p ? ns_of(p->name) : @"Custom";
}

- (NSString*)watched {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    NSMutableString* s = [NSMutableString new];
    [s appendFormat:@"%@|%@|%d|%d", ns_of(step.detail), ns_of(step.button), VIaSetup.shared.going, VIaGame.shared.playing];
    for (const Check& c : checks) [s appendFormat:@"|%@%d%@", ns_of(c.key), static_cast<int>(c.state), c.key == "shaders" ? ns_of(c.detail) : @""];
    [s appendFormat:@"|%@|%@|%@|%@", VIaGame.shared.name, ns_of(BadEnd().started), PresetName(), VIaPadHub.shared.primary.name];
    [s appendFormat:@"|%@|%d|%lu", ns_of(kChosen("graphics")), VIaSettings.shared.touchControlsEnabled, (unsigned long)[VIaSaves inUse].files];
    return s;
}

- (void)rebuild {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    const BOOL waiting = !step.waits_for.empty(), going = VIaSetup.shared.going;
    __weak VIaPlayViewController* weak = self;

    NSString* detail = ns_of(step.detail);
    if (waiting) detail = [detail stringByAppendingString:going ? @" The game starts by itself after that; press again to stop it." : @" Press to start the game by itself after that."];
    _detail.text = detail;

    [_play removeFromSuperview];
    NSString* name = step.starts_game && step.fix == Check::Fix::None && [VIaSaves inUse].files ? @"Continue" : ns_of(step.button);
    VIaButton* b = [VIaButton buttonWithTitle:name symbol:nil style:VIaButtonStylePlay tapped:^(UIView*) {
        if (weak) [VIaSetup.shared goFrom:weak];
    }];
    b.waiting = waiting;
    b.enabled = !VIaGame.shared.playing && (step.starts_game || step.fix != Check::Fix::None || waiting);
    b.accessibilityIdentifier = @"play";
    _play = b;
    [self.view addSubview:b];

    [_steps removeFromSuperview];
    _steps = [UIStackView new];
    _steps.spacing = U(15);
    _steps.alignment = UIStackViewAlignmentCenter;
    if ([VIaJit busy] && [VIaJit stikDebugInstalled]) {
        [_steps addArrangedSubview:[VIaButton buttonWithTitle:@"Open StikDebug" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView*) { [VIaSetup.shared openStikDebug]; }]];
    } else {
        const struct { const char* key; NSString* name; } steps[] = {{"game", @"Game files"}, {"shaders", @"Shaders"}, {"jit", @"JIT"}};
        for (const auto& s : steps) {
            const Check* c = via::app::find_check(checks, s.key);
            const Check::State state = c ? c->state : Check::State::ToDo;
            NSString* symbol = state == Check::State::Fine ? @"checkmark" : state == Check::State::Problem ? @"xmark" : state == Check::State::Working ? @"hourglass" : @"circle";
            [_steps addArrangedSubview:[VIaChipView chip:s.name symbol:symbol status:VIaStatusOf(state)]];
        }
    }
    [self.view addSubview:_steps];

    const BOOL boost = kChosen("boost") == "on";
    _boostText.text = boost ? @"Everything for more frames." : @"Off. Your own settings count.";
    [_boost removeFromSuperview];
    _boost = [VIaButton buttonWithTitle:boost ? @"On" : @"Turn on" symbol:boost ? @"checkmark" : @"bolt.fill" style:VIaButtonStylePrimary tapped:^(UIView*) {
        [VIaSettings.shared set:boost ? "off" : "on" of:"boost"];
    }];
    _boost.accessibilityIdentifier = @"boost";
    [self.view addSubview:_boost];

    [_note removeFromSuperview];
    _note = [self noteFrom:checks];
    if (_note) [self.view addSubview:_note];

    _tiles[0].sub.text = VIaGame.shared.name ?: @"No game yet";
    _tiles[1].sub.text = PresetName();
    _tiles[2].sub.text = ns_of(label_of(via::app::option("graphics"), kChosen("graphics")));
    _tiles[3].sub.text = VIaPadHub.shared.primary.name ?: VIaSettings.shared.touchControlsEnabled ? @"On-screen buttons" : @"No controller";
    _tiles[4].sub.text = !VIaGame.shared.name ? @"Folder, ZIP or RAR" : VIaGame.shared.unpacked ? @"In this app" : @"In the Files app";
    [self.view setNeedsLayout];
}

// The one thing worth telling, the most important first.
- (UIView*)noteFrom:(const std::vector<Check>&)checks {
    __weak VIaPlayViewController* weak = self;
    const RunLogState run = BadEnd();
    if (!run.started.empty()) {
        NSString* title = [self endOf:run].firstObject;
        return [self note:title detail:@"Tap to see why and to send the log." tapped:^{ [weak tellEnd]; }];
    }
    if (VIaDeviceInfo.thermalLevel >= 2) return [self note:@"This iPhone is hot" detail:@"It slows down by itself. Let it cool, or play without its case." tapped:nil];
    if (VIaDeviceInfo.lowPowerMode) return [self note:@"Low Power Mode is on" detail:@"It halves the speed of the display. Turn it off for more frames." tapped:nil];
    for (const char* key : {"missing", "shaders", "jit"})
        if (const Check* c = via::app::find_check(checks, key); c && c->state != Check::State::Fine)
            if (VIaGame.shared.name) return [self note:ns_of(c->title) detail:ns_of(c->detail) tapped:^{ [VIaRootViewController over:weak].page = VIaPageSupport; }];
    return nil;
}

- (UIView*)note:(NSString*)title detail:(NSString*)detail tapped:(void (^)(void))tapped {
    UIControl* v = [UIControl new];
    v.backgroundColor = [VIaTheme.background colorWithAlphaComponent:0.86];
    UIView* bar = [UIView new];
    bar.backgroundColor = VIaTheme.accentA;
    UILabel* t = [VIaRows label:title size:U(13.3) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    UILabel* d = [VIaRows label:detail size:U(11.8) weight:UIFontWeightRegular color:VIaTheme.textSecondary];
    t.numberOfLines = 1;
    d.numberOfLines = 2;
    UIStackView* text = [[UIStackView alloc] initWithArrangedSubviews:@[ t, d ]];
    text.axis = UILayoutConstraintAxisVertical;
    text.spacing = U(1);
    text.userInteractionEnabled = NO;
    for (UIView* one in @[ bar, text ]) {
        one.translatesAutoresizingMaskIntoConstraints = NO;
        [v addSubview:one];
    }
    [NSLayoutConstraint activateConstraints:@[
        [bar.leadingAnchor constraintEqualToAnchor:v.leadingAnchor], [bar.topAnchor constraintEqualToAnchor:v.topAnchor], [bar.bottomAnchor constraintEqualToAnchor:v.bottomAnchor],
        [bar.widthAnchor constraintEqualToConstant:U(2.6)], [text.leadingAnchor constraintEqualToAnchor:bar.trailingAnchor constant:U(11)],
        [text.trailingAnchor constraintEqualToAnchor:v.trailingAnchor constant:-U(11)], [text.centerYAnchor constraintEqualToAnchor:v.centerYAnchor],
    ]];
    if (tapped) [v addAction:[UIAction actionWithHandler:^(UIAction*) { tapped(); }] forControlEvents:UIControlEventTouchUpInside];
    v.isAccessibilityElement = YES;
    v.accessibilityLabel = title;
    v.accessibilityIdentifier = @"note";
    return v;
}

// What to call the end of the last run, and why it was.
- (NSArray<NSString*>*)endOf:(const RunLogState&)run {
    using K = RunLogState::Kind;
    const via::app::RunEnd end = via::app::run_end(via::app::run_log_read_tail([VIaEngineBridge runLogDirectory].fileSystemRepresentation, 1 << 20));
    NSString* title = !end.headline.empty()         ? ns_of(end.headline)
                      : run.kind == K::EndedTheApp  ? @"The app closed during the game"
                      : run.kind == K::EndedByTitle ? [NSString stringWithFormat:@"The game ended itself with code %d", run.exit_code]
                                                    : [NSString stringWithFormat:@"The engine stopped with status %d", run.exit_code];
    NSString* why = !end.headline.empty() || (run.kind == K::EndedTheApp && !end.detail.empty()) ? ns_of(end.detail)
                    : run.kind == K::EndedTheApp ? @"Either the engine crashed or iOS closed the app, for example because it needed the memory. The log tells which."
                                                 : @"What the engine wrote up to then is in the log.";
    return @[ title, why ];
}

- (void)tellEnd {
    const RunLogState run = BadEnd();
    if (run.started.empty()) return;
    NSArray<NSString*>* end = [self endOf:run];
    NSString* started = ns_of(run.started);
    __weak VIaPlayViewController* weak = self;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:end[0] message:end[1] preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Share log" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        VIaPlayViewController* page = weak;
        if (page) [page share:[NSURL fileURLWithPath:ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation))] from:page.view];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Hide" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [NSUserDefaults.standardUserDefaults setObject:started forKey:kHiddenRunKey];
        [weak lookNow];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Close" style:UIAlertActionStyleCancel handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

#pragma mark - where it is

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const CGFloat w = self.view.bounds.size.width, h = self.view.bounds.size.height, m = [VIaPageViewController marginOf:self.view];
    const CGFloat top = U(61), strip = U(274.4), slant = U(18);
    _title.frame = CGRectMake(m, U(76), w * 0.56 - m, U(80));
    const CGFloat wide = w * 0.565 - m;
    const CGFloat high = MIN(U(52), ceil([_detail sizeThatFits:CGSizeMake(wide, CGFLOAT_MAX)].height));
    _detail.frame = CGRectMake(m, U(178) - high / 2, wide, high);
    const CGSize b = [_play systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
    const CGFloat bw = MIN(MAX(U(130), b.width), U(230));
    _play.frame = CGRectMake(m, U(208.8), bw, U(41.8));
    const CGSize s = [_steps systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
    _steps.frame = CGRectMake(m + bw + U(18), U(229.7) - s.height / 2, s.width, s.height);

    _panel.slantLeft = w * 0.025;
    _panel.frame = CGRectMake(w * 0.589, top, w * 0.411, strip - top);
    const CGFloat px = w * 0.64;
    _boostTitle.frame = CGRectMake(px, U(76), w - m - px, U(46));
    _boostText.frame = CGRectMake(px, U(121), w - m - px, U(18));
    const CGSize bs = [_boost systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
    _boost.frame = CGRectMake(px, U(149), MAX(U(96), bs.width), U(38));
    _note.frame = CGRectMake(px - U(12), U(204), w - m - px + U(12), U(56));

    const CGFloat from[] = {0, 0.2552, 0.428, 0.597, 0.768, 1};
    for (NSUInteger i = 0; i < _tiles.count; ++i) {
        VIaTile* t = _tiles[i];
        const CGFloat x = i ? from[i] * w - slant : 0;
        t.slantLeft = i ? slant : 0;
        t.slantRight = i + 1 < _tiles.count ? slant : 0;
        t.frame = CGRectMake(x, strip, from[i + 1] * w - x - (i + 1 < _tiles.count ? U(1.2) : 0), h - strip);
        t.textAt = i ? slant + U(5) : m;
        [t setNeedsLayout];
    }
}

@end
