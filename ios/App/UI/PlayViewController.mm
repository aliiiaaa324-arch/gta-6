#import "PlayViewController.h"

#include <unistd.h>

#import "Components.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "EngineBridge.h"
#import "Game.h"
#import "JitBridge.h"
#import "Settings.h"
#import "SettingsViewController.h"
#import "Setup.h"
#import "ShaderCard.h"
#import "Shaders.h"

#include "RunLog.h"

using via::app::Check;
using via::app::ns_of;
using via::app::RunLogState;

static NSString* const kHiddenRunKey = @"via.hiddenRun";  // the start time of the run whose end is not shown any more

@implementation VIaPlayViewController

- (void)viewDidLoad {
    [super viewDidLoad];
    [self addGlow];
    for (NSNotificationName name in @[ VIaSetupDidChange, VIaSettingsDidChange, UIApplicationDidBecomeActiveNotification ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (void)addGlow {
    CAGradientLayer* g = [CAGradientLayer layer];
    g.type = kCAGradientLayerRadial;
    g.colors = @[ (id)[VIaTheme.accentA colorWithAlphaComponent:0.34].CGColor, (id)[VIaTheme.accentB colorWithAlphaComponent:0.08].CGColor,
                  (id)[VIaTheme.background colorWithAlphaComponent:0].CGColor ];
    g.locations = @[ @0, @0.55, @1 ];
    g.startPoint = CGPointMake(0.5, 0.5);
    g.endPoint = CGPointMake(1, 1);
    g.frame = CGRectMake(-140, -260, 720, 720);
    UIView* v = [UIView new];
    v.userInteractionEnabled = NO;
    [v.layer addSublayer:g];
    [self.view insertSubview:v atIndex:0];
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

static NSString* ValueOf(const via::app::Option& o) { return ns_of(label_of(o, [VIaSettings.shared valueOf:o.key])); }

- (NSString*)watched {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    NSMutableString* s = [NSMutableString new];
    [s appendFormat:@"%@|%@|%@|%d|%d", ns_of(step.headline), ns_of(step.detail), ns_of(step.button), VIaSetup.shared.going, VIaGame.shared.playing];
    for (const Check& c : checks) [s appendFormat:@"|%@%d", ns_of(c.key), static_cast<int>(c.state)];
    [s appendFormat:@"|%@|%llu|%@|%d", VIaGame.shared.name, VIaGame.shared.storedBytes, ns_of(BadEnd().started), [VIaShaderCard needed] ? 1 + VIaShaders.shared.paused : 0];
    for (const via::app::Option& o : via::app::options())
        if (o.quick) [s appendFormat:@"|%@", ValueOf(o)];
    for (NSDictionary<NSString*, NSString*>* u in [VIaGame.shared unfinishedUnpacks]) [s appendFormat:@"|%@", u[@"folder"]];
    return s;
}

- (void)rebuild {
    [self resetContentWithTitle:@"GTA VI Port" subtitle:[VIaDeveloperMode isDeveloperBuild] ? @"Developer build" : nil logo:YES];
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    UIStackView* c = self.content;

    UILabel* headline = [UILabel new];
    headline.text = ns_of(step.headline);
    headline.font = [VIaTheme font:52 weight:UIFontWeightBlack];
    headline.textColor = VIaTheme.textPrimary;
    headline.adjustsFontSizeToFitWidth = YES;
    headline.accessibilityIdentifier = @"headline";
    [c setCustomSpacing:44 afterView:c.arrangedSubviews.lastObject];
    [c addArrangedSubview:headline];
    if (!step.detail.empty()) {
        [c setCustomSpacing:6 afterView:headline];
        UILabel* detail = [VIaRows caption:ns_of(step.detail)];
        detail.font = [VIaTheme font:16 weight:UIFontWeightMedium];
        [c addArrangedSubview:detail];
    }
    [c addArrangedSubview:[self stepsFrom:checks]];
    [c addArrangedSubview:[self buttonFor:step]];
    if ([VIaJit busy] && [VIaJit stikDebugInstalled])
        [c addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Open StikDebug" symbol:@"arrow.up.forward.app" style:VIaButtonStyleSecondary tapped:^(UIView*) {
            [VIaSetup.shared openStikDebug];
        }]];

    if ([VIaShaderCard needed]) [c addArrangedSubview:[VIaShaderCard new]];
    [c addArrangedSubview:[self quickOptions]];

    const RunLogState run = BadEnd();
    if (!run.started.empty()) [c addArrangedSubview:[self cardForBadEnd:run]];
    [c addArrangedSubview:[self gameCard]];
}

- (UIView*)stepsFrom:(const std::vector<Check>&)checks {
    UIStackView* row = [UIStackView new];
    row.spacing = 8;
    const struct { const char* key; NSString* name; } steps[] = {{"game", @"Game files"}, {"shaders", @"Shaders"}, {"jit", @"JIT"}};
    for (const auto& s : steps) {
        const Check* c = via::app::find_check(checks, s.key);
        const Check::State state = c ? c->state : Check::State::ToDo;
        NSString* symbol = state == Check::State::Fine ? @"checkmark" : state == Check::State::Problem ? @"xmark" : state == Check::State::Working ? @"hourglass" : @"circle";
        [row addArrangedSubview:[VIaChipView chip:s.name symbol:symbol status:VIaStatusOf(state)]];
    }
    UIView* rest = [UIView new];
    [rest setContentHuggingPriority:1 forAxis:UILayoutConstraintAxisHorizontal];
    [row addArrangedSubview:rest];
    return row;
}

- (UIView*)buttonFor:(const via::app::PlayStep&)step {
    NSString* symbol = @"play.fill";
    switch (step.fix) {
        case Check::Fix::None: break;
        case Check::Fix::AddGame: symbol = @"folder.badge.plus"; break;
        case Check::Fix::FinishUnpacking: symbol = @"archivebox"; break;
        case Check::Fix::PrepareShaders: symbol = @"cube.transparent"; break;
        case Check::Fix::EnableJit: symbol = @"bolt.fill"; break;
        case Check::Fix::TestEngine: symbol = @"cpu"; break;
    }
    const BOOL waiting = !step.waits_for.empty();
    const BOOL going = VIaSetup.shared.going;
    __weak VIaPlayViewController* weak = self;
    VIaGradientButton* b = [VIaGradientButton buttonWithTitle:ns_of(step.button) symbol:waiting ? nil : symbol style:VIaButtonStylePlay tapped:^(UIView*) {
        if (weak) [VIaSetup.shared goFrom:weak];
    }];
    if (waiting) {
        UIButtonConfiguration* look = b.configuration;
        look.showsActivityIndicator = YES;
        b.configuration = look;
    }
    b.enabled = !VIaGame.shared.playing && (step.starts_game || step.fix != Check::Fix::None || waiting);
    b.accessibilityIdentifier = @"play";
    _play = b;
    NSString* note = !waiting ? nil : going ? @"The game starts by itself once this is done. Press again to stop that." : @"Press to start the game by itself once this is done.";
    if (!note) return b;
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:@[ b, [VIaRows caption:note] ]];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 8;
    return v;
}

// One field for each of the settings people change most; a press on any opens them.
- (UIView*)quickOptions {
    UIStackView* row = [UIStackView new];
    row.spacing = 8;
    row.distribution = UIStackViewDistributionFillEqually;
    __weak VIaPlayViewController* weak = self;
    for (const via::app::Option& o : via::app::options()) {
        if (!o.quick) continue;
        UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
        c.title = ValueOf(o);
        c.subtitle = ns_of(o.title);
        c.titleAlignment = UIButtonConfigurationTitleAlignmentCenter;
        c.titlePadding = 3;
        c.contentInsets = NSDirectionalEdgeInsetsMake(10, 4, 10, 4);
        c.titleLineBreakMode = c.subtitleLineBreakMode = NSLineBreakByTruncatingTail;
        c.titleTextAttributesTransformer = ^NSDictionary*(NSDictionary*) {
            return @{NSFontAttributeName : [VIaTheme font:15 weight:UIFontWeightBold], NSForegroundColorAttributeName : VIaTheme.textPrimary};
        };
        c.subtitleTextAttributesTransformer = ^NSDictionary*(NSDictionary*) {
            return @{NSFontAttributeName : [VIaTheme font:11 weight:UIFontWeightMedium], NSForegroundColorAttributeName : VIaTheme.textSecondary};
        };
        c.background.backgroundColor = VIaTheme.card;
        c.background.cornerRadius = 14;
        c.background.strokeColor = VIaTheme.stroke;
        c.background.strokeWidth = 1;
        UIButton* b = [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithHandler:^(UIAction*) { [weak changeQuickOptions]; }]];
        b.accessibilityHint = @"Changes the settings";
        [row addArrangedSubview:b];
    }
    return row;
}

- (void)changeQuickOptions {
    VIaSettingsViewController* page = [VIaSettingsViewController new];
    page.quick = YES;
    UISheetPresentationController* sheet = page.sheetPresentationController;
    sheet.detents = @[ UISheetPresentationControllerDetent.mediumDetent, UISheetPresentationControllerDetent.largeDetent ];
    sheet.prefersGrabberVisible = YES;
    [self presentViewController:page animated:YES completion:nil];
}

- (UIView*)cardForBadEnd:(const RunLogState&)run {
    using K = RunLogState::Kind;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Last run" symbol:@"exclamationmark.bubble"];
    const via::app::RunEnd end = via::app::run_end(via::app::run_log_read_tail([VIaEngineBridge runLogDirectory].fileSystemRepresentation, 1 << 20));
    NSString* title = !end.headline.empty()         ? ns_of(end.headline)
                      : run.kind == K::EndedTheApp  ? @"The app closed while the game was running"
                      : run.kind == K::EndedByTitle ? [NSString stringWithFormat:@"The game ended itself with code %d", run.exit_code]
                                                    : [NSString stringWithFormat:@"The engine stopped with status %d", run.exit_code];
    NSString* why = !end.headline.empty() || (run.kind == K::EndedTheApp && !end.detail.empty()) ? ns_of(end.detail)
                    : run.kind == K::EndedTheApp ? @"Either the engine crashed or iOS closed the app, for example because it needed the memory. The log tells which."
                                                 : @"What the engine wrote up to then is in the log.";
    [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad text:title detail:why]];
    __weak VIaPlayViewController* weak = self;
    NSString* started = ns_of(run.started);
    UIStackView* buttons = [[UIStackView alloc] initWithArrangedSubviews:@[
        [VIaGradientButton buttonWithTitle:@"Share log" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary tapped:^(UIView* b) {
            [weak share:[NSURL fileURLWithPath:ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation))] from:b];
        }],
        [VIaGradientButton buttonWithTitle:@"Hide" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView*) {
            [NSUserDefaults.standardUserDefaults setObject:started forKey:kHiddenRunKey];
            [weak lookNow];
        }],
    ]];
    buttons.spacing = 10;
    buttons.distribution = UIStackViewDistributionFillEqually;
    [card.stack addArrangedSubview:buttons];
    return card;
}

- (UIView*)gameCard {
    VIaGame* game = VIaGame.shared;
    __weak VIaPlayViewController* weak = self;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Your game" symbol:@"opticaldisc.fill"];
    if (game.name) {
        NSString* place = !game.unpacked ? @"Read where it is, in the Files app."
                          : game.storedBytes ? [NSString stringWithFormat:@"Unpacked into this app, %@.", [VIaTheme formatBytes:game.storedBytes]] : @"Unpacked into this app.";
        const Check* found = nullptr;
        const std::vector<Check> checks = [VIaSetup.shared checks];
        found = via::app::find_check(checks, "game");
        NSString* detail = found && found->state == Check::State::Fine ? [ns_of(found->detail) stringByAppendingFormat:@"\n%@", place] : place;
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusOf(found ? found->state : Check::State::ToDo) text:game.name detail:detail]];
        UIStackView* buttons = [[UIStackView alloc] initWithArrangedSubviews:@[
            [VIaGradientButton buttonWithTitle:@"Change" symbol:@"folder" style:VIaButtonStyleSecondary tapped:^(UIView*) {
                if (weak) [VIaSetup.shared fix:Check::Fix::AddGame from:weak];
            }],
            [VIaGradientButton buttonWithTitle:@"Remove" symbol:@"trash" style:VIaButtonStyleDestructive tapped:^(UIView*) {
                if (weak) [VIaGame.shared removeFrom:weak];
            }],
        ]];
        buttons.spacing = 10;
        buttons.distribution = UIStackViewDistributionFillEqually;
        [card.stack addArrangedSubview:buttons];
    } else {
        [card.stack addArrangedSubview:[VIaRows caption:@"The app plays your own copy of the Xbox Series version. A folder stays where it is and is only read; a ZIP or RAR is unpacked into this app's storage. It does not download games, has no Torrent, and does not open protected archives."]];
    }
    NSArray<NSDictionary<NSString*, NSString*>*>* unfinished = [game unfinishedUnpacks];
    for (NSDictionary<NSString*, NSString*>* u in unfinished)
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn
                                                  text:[NSString stringWithFormat:@"“%@” is not unpacked completely", u[@"folder"]]
                                                detail:u[@"archive"].length
                                                    ? [NSString stringWithFormat:@"The app was closed in the middle of it. Add “%@” again (with all its parts) and it goes on where it stopped, or delete what is there.", u[@"archive"]]
                                                    : @"The app was closed in the middle of it. Add the archive again, or delete what is there."]];
    if (unfinished.count)
        [card.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Delete unfinished files" symbol:@"trash" style:VIaButtonStyleDestructive tapped:^(UIView*) {
            if (weak) [VIaGame.shared deleteUnfinishedFrom:weak];
        }]];
    return card;
}

@end
