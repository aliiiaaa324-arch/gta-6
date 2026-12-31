#import "SetupViewController.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "DiagnosticsViewController.h"
#import "EngineBridge.h"
#import "JitBridge.h"
#import "LayersViewController.h"
#import "LogBuffer.h"
#import "Reports.h"
#import "Setup.h"

#include "RunLog.h"

using via::app::Check;
using via::app::ns_of;

@implementation VIaSetupViewController

- (void)viewDidLoad {
    [super viewDidLoad];
    for (NSNotificationName name in @[ VIaSetupDidChange, UIApplicationDidBecomeActiveNotification ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (NSString*)watched {
    NSMutableString* s = [NSMutableString new];
    // The number of ready shaders changes several times a second, and a page that is made anew all the time takes no taps.
    for (const Check& c : [VIaSetup.shared checks])
        [s appendFormat:@"%@|%d|%@|", ns_of(c.key), static_cast<int>(c.state), c.key == "shaders" && c.state == Check::State::Fine ? @"" : ns_of(c.detail)];
    return s;
}

- (NSArray<NSString*>*)sections { return @[ @"Checks", @"JIT", @"This phone", @"Help" ]; }

- (void)rebuild {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const size_t problems = count_of(checks, Check::State::Problem), todo = count_of(checks, Check::State::ToDo);
    NSMutableString* sum = [NSMutableString stringWithFormat:@"%zu of %zu fine", count_of(checks, Check::State::Fine), checks.size()];
    if (problems) [sum appendFormat:@"  ·  %zu to fix", problems];
    if (todo) [sum appendFormat:@"  ·  %zu to do", todo];
    __weak VIaSetupViewController* weak = self;
    const Check* next = via::app::next_fix(checks);
    const Check::Fix fix = next ? next->fix : Check::Fix::None;
    VIaButton* go = nil;
    if (next) {
        go = [VIaButton buttonWithTitle:ns_of(next->button) symbol:nil style:VIaButtonStylePrimary tapped:^(UIView*) {
            if (weak) [VIaSetup.shared fix:fix from:weak];
        }];
        go.accessibilityIdentifier = @"fix";
    }
    [self resetContentUnder:[VIaRows label:sum size:13 * VIaTheme.unit weight:UIFontWeightMedium color:VIaTheme.textLight] end:go];
    NSString* now = self.sectionName;
    if ([now isEqualToString:@"JIT"]) return [self showJit:checks];
    if ([now isEqualToString:@"This phone"]) return [self showPhone];
    if ([now isEqualToString:@"Help"]) return [self showHelp];
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    for (const Check& check : checks) [rows addObject:[self rowFor:check]];
    [rows addObject:[VIaRows row:@"Look at everything again" detail:nil end:[VIaRows button:@"Check again" tapped:^(UIView*) {
        [VIaSetup.shared readAgain];
        [weak rebuild];
    }]]];
    [rows addObject:[self discordRow]];
    [self addRows:rows];
}

- (UIView*)rowFor:(const Check&)check {
    UIView* text = [VIaRows status:VIaStatusOf(check.state) text:ns_of(check.title) detail:check.detail.empty() ? nil : ns_of(check.detail)];
    const BOOL debugger = check.key == "jit" && check.state == Check::State::Working && [VIaJit stikDebugInstalled];
    const Check::Fix fix = check.fix;
    __weak VIaSetupViewController* weak = self;
    NSMutableArray<UIView*>* all = [NSMutableArray arrayWithObject:text];
    if (fix != Check::Fix::None || debugger) [all addObject:[VIaRows button:debugger ? @"Open StikDebug" : ns_of(check.button) tapped:^(UIView*) {
        if (debugger) [VIaSetup.shared openStikDebug];
        else if (weak) [VIaSetup.shared fix:fix from:weak];
    }]];
    [all.lastObject setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:all];
    v.alignment = UIStackViewAlignmentCenter;
    v.spacing = 14 * VIaTheme.unit;
    v.layoutMarginsRelativeArrangement = YES;
    v.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(9 * VIaTheme.unit, 0, 9 * VIaTheme.unit, 0);
    return v;
}

// What the engine needs so that iOS lets it run code it makes itself, on the phone alone. The steps are those of StikDebug 3.4.
- (void)showJit:(const std::vector<Check>&)checks {
    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    if (const Check* c = via::app::find_check(checks, "jit")) [rows addObject:[self rowFor:*c]];
    NSArray<NSArray<NSString*>*>* steps = @[
        @[ @"Install StikDebug", @"With the same signing app as this one, and with its own Bundle ID kept." ],
        @[ @"Turn on Developer Mode", @"iPhone Settings, Privacy & Security, Developer Mode. The iPhone restarts." ],
        @[ @"Pair the iPhone with itself", @"On Wi-Fi: StikDebug, Settings, Pair a Device, Pair iPhone or iPad. Then in iPhone Settings, Developer Mode, tap Pair. This way needs iOS 27; iOS 26 needs a computer once." ],
        @[ @"Set up the loopback VPN", @"StikDebug, Settings, Set Up Loopback VPN: get Clash Mi, import the loopback profile, choose it there and turn the VPN on." ],
        @[ @"Enable JIT", @"With the button above. StikDebug opens and comes back here; do it again after each start of this app." ],
    ];
    [steps enumerateObjectsUsingBlock:^(NSArray<NSString*>* step, NSUInteger i, BOOL*) {
        [rows addObject:[VIaRows row:[NSString stringWithFormat:@"%lu  %@", (unsigned long)i + 1, step[0]] detail:step[1] end:nil]];
    }];
    [self addRows:rows];
}

- (void)showPhone {
    __weak VIaSetupViewController* weak = self;
    const uint64_t may_hold = via::app::may_hold_bytes();
    NSMutableArray<UIView*>* rows = [NSMutableArray arrayWithArray:@[
        [VIaRows key:@"Model" value:ns_of(via::app::this_phone().name)], [VIaRows key:@"iOS" value:[VIaDeviceInfo systemVersion]],
        [VIaRows key:@"GPU" value:[VIaDeviceInfo metalDeviceName]], [VIaRows key:@"Screen" value:[VIaDeviceInfo screenDescription]],
        [VIaRows key:@"Free storage" value:[VIaTheme formatBytes:[VIaDeviceInfo freeDiskBytes]]],
    ]];
    if (may_hold) [rows addObject:[VIaRows key:@"Memory for this app" value:[VIaTheme formatBytes:may_hold]]];
    for (UIStackView* fact in rows) {
        fact.layoutMarginsRelativeArrangement = YES;
        fact.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(8, 0, 8, 0);
    }
    [rows addObject:[VIaRows row:@"Everything measured here" detail:@"Memory, JIT, the graphics chip, the engine's own test." end:[VIaRows button:@"Open" tapped:^(UIView*) { [weak openDetails]; }]]];
    [self addRows:rows];
}

- (UIView*)discordRow {
    return [VIaRows row:@"Discord" detail:@"Questions, news and new versions." end:[VIaRows button:@"Join" tapped:^(UIView*) {
        [UIApplication.sharedApplication openURL:[NSURL URLWithString:@"https://discord.gg/pKW2ngrm3"] options:@{} completionHandler:nil];
    }]];
}

- (void)showHelp {
    __weak VIaSetupViewController* weak = self;
    NSString* log = ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation));
    const BOOL ran = [NSFileManager.defaultManager fileExistsAtPath:log];
    UIButton* share = [VIaRows button:@"Share" tapped:^(UIView* b) { [weak share:[NSURL fileURLWithPath:log] from:b]; }];
    share.enabled = ran;
    NSMutableArray<UIView*>* rows = [NSMutableArray arrayWithObject:[self discordRow]];
    if (VIaReports.possible)
        [rows addObject:[VIaRows toggle:@"Send error logs" detail:@"By itself, to the Discord, when something went wrong. Others can read them there. Your folders and your player name are taken out." on:VIaReports.allowed changed:^(BOOL on) { VIaReports.allowed = on; }]];
    [rows addObjectsFromArray:@[
        [VIaRows row:@"Send the log" detail:ran ? @"What the engine wrote during the last game. Send it with a picture of what you saw." : @"There is one after the first game." end:share],
        [VIaRows row:@"Parts of the engine" detail:@"How a console game for another processor reaches this iPhone." end:[VIaRows button:@"Open" tapped:^(UIView*) { [weak openLayers]; }]],
        [VIaRows row:@"The game closes by itself" detail:@"Turn on FPS Boost, close other apps and restart the iPhone before you play." end:nil],
        [VIaRows row:@"Nothing happens at the start" detail:@"The first start takes long: the graphics chip's programs are made then. The next ones are shorter." end:nil],
    ]];
    [self addRows:rows];
}

- (void)openDetails { [self open:[VIaDiagnosticsViewController new]]; }
- (void)openLayers { [self open:[VIaLayersViewController new]]; }

- (void)open:(UIViewController*)page { [self presentViewController:page animated:YES completion:nil]; }

@end
