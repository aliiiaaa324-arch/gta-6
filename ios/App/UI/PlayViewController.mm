#import "PlayViewController.h"

#include <unistd.h>

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "JitBridge.h"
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

// The large button: a surface in the colour of the page, a round field with a symbol in its middle, and what it does in the lower corner.
@interface VIaPlayButton : UIButton
- (instancetype)initWithName:(NSString*)name symbol:(NSString*)symbol waiting:(BOOL)waiting;
@end
@implementation VIaPlayButton {
    UIView* _round;
    UIView* _sign;
    UILabel* _name;
    BOOL _triangle;
}
- (instancetype)initWithName:(NSString*)name symbol:(NSString*)symbol waiting:(BOOL)waiting {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    self.backgroundColor = VIaTheme.accentA;
    self.layer.cornerRadius = U(24);
    self.layer.cornerCurve = kCACornerCurveContinuous;
    self.accessibilityLabel = name;
    _round = [UIView new];
    _round.backgroundColor = VIaTheme.textPrimary;
    if (waiting) {
        UIActivityIndicatorView* wheel = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
        wheel.color = VIaTheme.ink;
        [wheel startAnimating];
        _sign = wheel;
    } else {
        _triangle = [symbol isEqualToString:@"play.fill"];
        UIImageSymbolConfiguration* size = [UIImageSymbolConfiguration configurationWithPointSize:U(_triangle ? 46 : 36) weight:UIImageSymbolWeightBold];
        UIImageView* icon = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:symbol withConfiguration:size]];
        icon.contentMode = UIViewContentModeCenter;
        icon.tintColor = VIaTheme.ink;
        _sign = icon;
    }
    _name = [UILabel new];
    _name.attributedText = [VIaTheme heading:name size:U(18.5) color:UIColor.whiteColor];
    _name.adjustsFontSizeToFitWidth = YES;
    _name.minimumScaleFactor = 0.6;
    for (UIView* v in @[ _round, _sign, _name ]) {
        v.userInteractionEnabled = NO;
        [self addSubview:v];
    }
    return self;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const CGSize s = self.bounds.size;
    const CGFloat d = U(112);
    const CGPoint middle = CGPointMake(s.width / 2, s.height / 2 - U(10));
    _round.bounds = CGRectMake(0, 0, d, d);
    _round.center = middle;
    _round.layer.cornerRadius = d / 2;
    _sign.bounds = CGRectMake(0, 0, d, d);
    _sign.center = CGPointMake(middle.x + (_triangle ? U(4) : 0), middle.y);
    _name.frame = CGRectMake(U(20), s.height - U(43), s.width - U(40), U(28));
}
- (void)setHighlighted:(BOOL)highlighted {
    [super setHighlighted:highlighted];
    [UIView animateWithDuration:0.12 animations:^{
        self.transform = highlighted ? CGAffineTransformMakeScale(0.975, 0.975) : CGAffineTransformIdentity;
        self->_round.transform = highlighted ? CGAffineTransformMakeScale(0.93, 0.93) : CGAffineTransformIdentity;
    }];
}
@end

@implementation VIaPlayViewController {
    UILabel *_title, *_detail;
    UIView *_state, *_note, *_debugger;
    UISwitch* _boost;
    NSArray<UIView*>*_parts, *_lines;  // the rows in _state, and what is between them
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.scroll.superview.hidden = YES;  // this page has a place for everything
    _title = [UILabel new];
    _title.attributedText = [[NSAttributedString alloc] initWithString:@"Story Mode" attributes:@{NSFontAttributeName : [VIaTheme heavy:U(45)], NSForegroundColorAttributeName : VIaTheme.textPrimary, NSKernAttributeName : @(-U(1.2))}];
    _title.accessibilityIdentifier = @"headline";
    _detail = [VIaRows label:@"" size:U(12.8) weight:UIFontWeightRegular color:VIaTheme.textSecondary];
    _detail.numberOfLines = 3;
    _detail.adjustsFontSizeToFitWidth = YES;
    _detail.minimumScaleFactor = 0.75;
    for (UIView* v in @[ _title, _detail ]) [self.view addSubview:v];
    for (NSNotificationName name in @[ VIaSetupDidChange, VIaSettingsDidChange, VIaSavesDidChange, UIApplicationDidBecomeActiveNotification,
                                       NSProcessInfoThermalStateDidChangeNotification, NSProcessInfoPowerStateDidChangeNotification ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(changed) name:name object:nil];
}

- (void)changed { dispatch_async(dispatch_get_main_queue(), ^{ [self lookNow]; }); }  // some of these come on other threads

#pragma mark - what it shows

// How the last run ended, when that was not as it should be and the person has not put it away.
static RunLogState BadEnd() {
    const RunLogState run = via::app::run_log_state([VIaEngineBridge runLogDirectory].fileSystemRepresentation, static_cast<uint32_t>(getpid()), 0);
    if (!ended_badly(run) || [ns_of(run.started) isEqualToString:[NSUserDefaults.standardUserDefaults stringForKey:kHiddenRunKey]]) return {};
    return run;
}

- (NSString*)watched {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    NSMutableString* s = [NSMutableString new];
    [s appendFormat:@"%@|%@|%d|%d", ns_of(step.detail), ns_of(step.button), VIaSetup.shared.going, VIaGame.shared.playing + VIaGame.shared.paused];
    for (const Check& c : checks) [s appendFormat:@"|%@%d%@", ns_of(c.key), static_cast<int>(c.state), c.key == "shaders" ? ns_of(c.detail) : @""];
    [s appendFormat:@"|%@|%@|%@|%lu|%d", VIaGame.shared.name, ns_of(BadEnd().started), ns_of(kChosen("boost") + via::app::words_of([VIaSettings.shared changesAfterBadEnd])), (unsigned long)[VIaSaves inUse].files, VIaGame.shared.unpacked];
    [s appendFormat:@"|%ld%d%d", (long)VIaDeviceInfo.thermalLevel, VIaDeviceInfo.lowPowerMode, [VIaJit busy]];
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
    const BOOL paused = VIaGame.shared.paused;
    if (paused) _detail.text = @"The game stands still where you left it.";
    else if (going && step.starts_game) _detail.text = @"Looking through the game's files.";
    const BOOL starts = step.starts_game && step.fix == Check::Fix::None;
    NSString* symbol = step.fix == Check::Fix::None || waiting ? @"play.fill" : step.fix == Check::Fix::AddGame ? @"folder.fill" : step.fix == Check::Fix::EnableJit ? @"bolt.fill" : @"arrow.right";
    VIaPlayButton* b = [[VIaPlayButton alloc] initWithName:paused ? @"Back to the game" : going && starts ? @"Checking the files" : starts && [VIaSaves inUse].files ? @"Continue" : ns_of(step.button) symbol:paused ? @"play.fill" : symbol waiting:!paused && (waiting || (going && starts))];
    [b addAction:[UIAction actionWithHandler:^(UIAction*) {
        if (!weak) return;
        if (VIaGame.shared.paused) [VIaGame.shared goBackFrom:weak];
        else [VIaSetup.shared goFrom:weak];
    }] forControlEvents:UIControlEventTouchUpInside];
    b.enabled = paused || (!VIaGame.shared.playing && (step.starts_game || step.fix != Check::Fix::None || waiting));
    b.accessibilityIdentifier = @"play";
    _play = b;
    [self.view addSubview:b];

    [_debugger removeFromSuperview];
    _debugger = nil;
    if ([VIaJit busy] && [VIaJit stikDebugInstalled]) {
        _debugger = [VIaButton buttonWithTitle:@"Open StikDebug" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView*) { [VIaSetup.shared openStikDebug]; }];
        [self.view addSubview:_debugger];
    }

    [_state removeFromSuperview];
    _state = [UIView new];
    [VIaRows makeCard:_state];
    NSString* files = VIaGame.shared.name ? @"Found" : @"Folder, ZIP or files";
    const struct { const char* key; NSString* name; NSString* fine; } parts[] = {{"game", @"Game files", files}, {"shaders", @"Shaders", @"Ready"}, {"jit", @"JIT", @"On"}};
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    for (const auto& p : parts) {
        const Check* c = via::app::find_check(checks, p.key);
        Check::State state = c ? c->state : Check::State::ToDo;
        const bool part = p.key == std::string("game") && state == Check::State::Fine && (via::app::find_check(checks, "missing") || via::app::find_check(checks, "files") || via::app::find_check(checks, "unpack"));
        if (part) state = Check::State::Problem;
        const BOOL game = p.key == std::string("game");
        NSString* word = part ? @"Not all right" : state == Check::State::Fine ? p.fine : state == Check::State::Working ? @"Being made ready" : state == Check::State::Problem ? @"Needs you" : game ? p.fine : @"To do";
        [rows addObject:[self part:p.name word:word status:VIaStatusOf(state) opens:game ? VIaPageSettings : VIaPageSupport]];
    }
    _boost = [UISwitch new];
    _boost.on = kChosen("boost") == "on";
    _boost.onTintColor = VIaTheme.accentA;
    _boost.accessibilityIdentifier = @"boost";
    _boost.accessibilityLabel = @"FPS Boost";
    [_boost addAction:[UIAction actionWithHandler:^(UIAction* a) { [VIaSettings.shared set:((UISwitch*)a.sender).on ? "on" : "off" of:"boost"]; }] forControlEvents:UIControlEventValueChanged];
    UILabel* name = [VIaRows label:@"FPS Boost" size:U(13.4) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    UIStackView* boost = [[UIStackView alloc] initWithArrangedSubviews:@[ name, [VIaRows caption:@"Lighter picture, more frames"], _boost ]];
    [name setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [_boost setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    boost.spacing = U(9);
    boost.alignment = UIStackViewAlignmentCenter;
    [rows addObject:boost];
    for (UIView* row in rows) [_state addSubview:row];
    _lines = @[ [VIaRows separator], [VIaRows separator], [VIaRows separator] ];
    for (UIView* line in _lines) [_state addSubview:line];
    _parts = rows;
    [self.view addSubview:_state];

    [_note removeFromSuperview];
    _note = waiting ? nil : [self note];
    if (_note) [self.view addSubview:_note];
    _detail.hidden = _note != nil;
    [self.view setNeedsLayout];
}

// One of the three things the game needs. A tap opens the page where it is told in full.
- (UIView*)part:(NSString*)title word:(NSString*)word status:(VIaStatus)status opens:(VIaPage)page {
    UIView* dot = [UIView new];
    dot.backgroundColor = [VIaTheme colorForStatus:status];
    dot.layer.cornerRadius = U(3.8);
    dot.translatesAutoresizingMaskIntoConstraints = NO;
    UILabel* t = [VIaRows label:title size:U(13.4) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    UILabel* w = [VIaRows label:word size:U(12.4) weight:UIFontWeightMedium color:VIaTheme.textSecondary];
    w.textAlignment = NSTextAlignmentRight;
    UIImageView* arrow = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"chevron.right" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:U(9) weight:UIImageSymbolWeightBold]]];
    arrow.tintColor = VIaTheme.border;
    [arrow setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* line = [[UIStackView alloc] initWithArrangedSubviews:@[ dot, t, w, arrow ]];
    line.alignment = UIStackViewAlignmentCenter;
    line.spacing = U(9);
    line.userInteractionEnabled = NO;
    line.translatesAutoresizingMaskIntoConstraints = NO;
    UIControl* row = [UIControl new];
    [row addSubview:line];
    [NSLayoutConstraint activateConstraints:@[
        [dot.widthAnchor constraintEqualToConstant:U(7.6)], [dot.heightAnchor constraintEqualToConstant:U(7.6)],
        [line.leadingAnchor constraintEqualToAnchor:row.leadingAnchor], [line.trailingAnchor constraintEqualToAnchor:row.trailingAnchor],
        [line.topAnchor constraintEqualToAnchor:row.topAnchor], [line.bottomAnchor constraintEqualToAnchor:row.bottomAnchor],
    ]];
    row.isAccessibilityElement = YES;
    row.accessibilityTraits = UIAccessibilityTraitButton;
    row.accessibilityLabel = [NSString stringWithFormat:@"%@: %@", title, word];
    __weak VIaPlayViewController* weak = self;
    [row addAction:[UIAction actionWithHandler:^(UIAction*) {
        VIaRootViewController* root = weak ? [VIaRootViewController over:weak] : nil;
        if (page == VIaPageSettings) [root openSettings:@"Game files"];
        else root.page = page;
    }] forControlEvents:UIControlEventTouchUpInside];
    return row;
}

// The one thing worth telling, the most important first.
- (UIView*)note {
    __weak VIaPlayViewController* weak = self;
    const RunLogState run = BadEnd();
    if (!run.started.empty()) {
        NSString* title = [self endOf:run].firstObject;
        return [self note:title detail:run.frame_test || [VIaSettings.shared changesAfterBadEnd].empty() ? @"Tap to see why and to send the log." : @"Settings that go against it are in place. Play again, or tap to see more." tapped:^{ [weak tellEnd]; }];
    }
    if (VIaDeviceInfo.thermalLevel >= 2) return [self note:@"This iPhone is hot" detail:@"It slows down by itself. Let it cool, or play without its case." tapped:nil];
    if (VIaDeviceInfo.lowPowerMode) return [self note:@"Low Power Mode is on" detail:@"It halves the speed of the display. Turn it off for more frames." tapped:nil];
    return nil;
}

- (UIView*)note:(NSString*)title detail:(NSString*)detail tapped:(void (^)(void))tapped {
    UIControl* v = [UIControl new];
    UIView* bar = [UIView new];
    bar.backgroundColor = VIaTheme.warn;
    bar.layer.cornerRadius = U(1.3);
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
                      : run.kind == K::EndedTheApp  ? (run.frame_test ? @"The app closed during the frame test" : @"The app closed during the game")
                      : run.frame_test              ? @"The frame test ended with an error"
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
    const via::app::Changes changes = run.frame_test ? via::app::Changes{} : [VIaSettings.shared changesAfterBadEnd];
    NSString* message = changes.empty() ? end[1] : [NSString stringWithFormat:@"%@\n\nThe next game starts with: %@.", end[1], ns_of(via::app::words_of(changes))];
    __weak VIaPlayViewController* weak = self;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:end[0] message:message preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Share log" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        VIaPlayViewController* page = weak;
        if (page) [page share:[NSURL fileURLWithPath:ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation))] from:page.view];
    }]];
    if (!changes.empty()) [a addAction:[UIAlertAction actionWithTitle:@"Use my settings" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { [VIaSettings.shared forgetBadEnds]; }]];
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
    const CGFloat top = self.view.safeAreaInsets.top + U(4), bottom = h - U(28), wide = (w - 2 * m) * 0.535, right = m + wide + U(26);
    _title.frame = CGRectMake(m, top, wide, U(54));
    const CGFloat under = CGRectGetMaxY(_title.frame) + U(3), card = bottom - U(172);
    const CGFloat high = MIN(card - under - U(8), ceil([_detail sizeThatFits:CGSizeMake(wide, CGFLOAT_MAX)].height));
    _detail.frame = CGRectMake(m, under, wide, high);
    _note.frame = CGRectMake(m, under, wide, U(38));
    _state.frame = CGRectMake(m, card, wide, bottom - card);
    const CGFloat step = (bottom - card) / MAX(_parts.count, 1), in = U(15);
    [_parts enumerateObjectsUsingBlock:^(UIView* row, NSUInteger i, BOOL*) { row.frame = CGRectMake(in, step * i, wide - 2 * in, step); }];
    [_lines enumerateObjectsUsingBlock:^(UIView* line, NSUInteger i, BOOL*) { line.frame = CGRectMake(in, step * (i + 1), wide - 2 * in, 1); }];
    if (CGAffineTransformIsIdentity(_play.transform)) _play.frame = CGRectMake(right, top, w - m - right, bottom - top);
    const CGSize d = [_debugger systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
    _debugger.frame = CGRectMake(w - m - d.width - U(14), top + U(14), d.width, d.height);
}

@end
