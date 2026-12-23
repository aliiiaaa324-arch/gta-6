#import "SetupViewController.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "DiagnosticsViewController.h"
#import "EngineBridge.h"
#import "JitBridge.h"
#import "LayersViewController.h"
#import "LogBuffer.h"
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

- (void)rebuild {
    const std::vector<Check> checks = [VIaSetup.shared checks];
    const size_t problems = count_of(checks, Check::State::Problem), todo = count_of(checks, Check::State::ToDo);
    NSMutableString* sum = [NSMutableString stringWithFormat:@"%zu of %zu fine", count_of(checks, Check::State::Fine), checks.size()];
    if (problems) [sum appendFormat:@"  ·  %zu to fix", problems];
    if (todo) [sum appendFormat:@"  ·  %zu to do", todo];
    [self resetContentWithTitle:@"Setup" subtitle:sum logo:NO];
    UIStackView* c = self.content;
    __weak VIaSetupViewController* weak = self;

    const Check* next = via::app::next_fix(checks);
    const Check::Fix fix = next ? next->fix : Check::Fix::None;
    VIaGradientButton* go = [VIaGradientButton buttonWithTitle:next ? ns_of(next->button) : @"Nothing to fix" symbol:next ? @"wrench.adjustable.fill" : @"checkmark"
                                                         style:VIaButtonStylePrimary tapped:^(UIView*) {
        if (weak) [VIaSetup.shared fix:fix from:weak];
    }];
    go.enabled = next != nullptr;
    go.hidden = !next && problems + todo > 0;  // what is left is not for a button
    go.accessibilityIdentifier = @"fix";
    VIaGradientButton* again = [VIaGradientButton buttonWithTitle:@"Check again" symbol:@"arrow.clockwise" style:VIaButtonStyleSecondary tapped:^(UIView*) {
        [VIaSetup.shared readAgain];
        [weak rebuild];
    }];
    UIStackView* buttons = [[UIStackView alloc] initWithArrangedSubviews:@[ go, again ]];
    buttons.axis = UILayoutConstraintAxisVertical;
    buttons.spacing = 10;
    [c addArrangedSubview:buttons];

    VIaCardView* list = [[VIaCardView alloc] initWithTitle:@"Checks" symbol:@"checklist"];
    for (const Check& check : checks) {
        if (list.stack.arrangedSubviews.count > 1) [list.stack addArrangedSubview:[VIaRows separator]];
        [list.stack addArrangedSubview:[self rowFor:check]];
    }
    [c addArrangedSubview:list];

    VIaCardView* phone = [[VIaCardView alloc] initWithTitle:@"This phone" symbol:@"iphone"];
    const uint64_t may_hold = via::app::may_hold_bytes();
    [phone.stack addArrangedSubview:[VIaRows key:@"Model" value:ns_of(via::app::this_phone().name)]];
    [phone.stack addArrangedSubview:[VIaRows key:@"iOS" value:[VIaDeviceInfo systemVersion]]];
    [phone.stack addArrangedSubview:[VIaRows key:@"GPU" value:[VIaDeviceInfo metalDeviceName]]];
    if (may_hold) [phone.stack addArrangedSubview:[VIaRows key:@"Memory for this app" value:[VIaTheme formatBytes:may_hold]]];
    [phone.stack addArrangedSubview:[VIaRows key:@"Screen" value:[VIaDeviceInfo screenDescription]]];
    [c addArrangedSubview:phone];

    VIaCardView* wrong = [[VIaCardView alloc] initWithTitle:@"Something wrong?" symbol:@"questionmark.bubble"];
    NSString* log = ns_of(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation));
    if ([NSFileManager.defaultManager fileExistsAtPath:log])
        [wrong.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Share the last run's log" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary tapped:^(UIView* b) {
            [weak share:[NSURL fileURLWithPath:log] from:b];
        }]];
    [wrong.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Everything about this phone" symbol:@"cpu" style:VIaButtonStyleSecondary tapped:^(UIView*) { [weak openDetails]; }]];
    [wrong.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Parts of the engine" symbol:@"square.stack.3d.down.right" style:VIaButtonStyleSecondary tapped:^(UIView*) {
        [weak openLayers];
    }]];
    [c addArrangedSubview:wrong];
}

- (UIView*)rowFor:(const Check&)check {
    UIView* text = [VIaRows status:VIaStatusOf(check.state) text:ns_of(check.title) detail:check.detail.empty() ? nil : ns_of(check.detail)];
    const BOOL debugger = check.key == "jit" && check.state == Check::State::Working && [VIaJit stikDebugInstalled];
    if (check.fix == Check::Fix::None && !debugger) return text;
    const Check::Fix fix = check.fix;
    __weak VIaSetupViewController* weak = self;
    UIButton* link = [VIaRows link:debugger ? @"Open StikDebug" : ns_of(check.button) tapped:^(UIView*) {
        if (debugger) [VIaSetup.shared openStikDebug];
        else if (weak) [VIaSetup.shared fix:fix from:weak];
    }];
    UIView* rest = [UIView new];
    UIStackView* end = [[UIStackView alloc] initWithArrangedSubviews:@[ rest, link ]];
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:@[ text, end ]];
    v.axis = UILayoutConstraintAxisVertical;
    return v;
}

- (void)openDetails { [self open:[VIaDiagnosticsViewController new]]; }
- (void)openLayers { [self open:[VIaLayersViewController new]]; }

- (void)open:(UIViewController*)page { [self presentViewController:page animated:YES completion:nil]; }

@end
