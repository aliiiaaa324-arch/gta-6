#import "SettingsViewController.h"

#import "Components.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "OptionRows.h"
#import "Settings.h"

#include <algorithm>

using via::app::ns_of;
using via::app::Option;

static bool Changed(const Option& o) { return [VIaSettings.shared valueOf:o.key] != o.usual; }

UIView* VIaProgrammingMenuChoice(BOOL hint) {
    UISegmentedControl* choice = [VIaRows choice:@[ @"Shown", @"Button", @"Hidden" ] selected:VIaConsole.state changed:^(NSInteger i) {
        VIaConsole.state = static_cast<VIaConsoleState>(i);
    }];
    choice.accessibilityIdentifier = @"console-state";
    if (!hint) return choice;
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:@[
        choice, [VIaRows caption:@"The list of every error and warning over every page, the game included. Button leaves a small round button with the number of errors. Hidden takes the Code "
                                 @"page away as well; Settings brings both back."]
    ]];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 8;
    return v;
}

@implementation VIaSettingsViewController

- (void)viewDidLoad {
    [super viewDidLoad];
    for (NSNotificationName name in @[ VIaSettingsDidChange, VIaConsoleDidChange ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (std::vector<Option>)shown {
    std::vector<Option> out;
    for (const Option& o : via::app::options())
        if ((!_quick || o.quick) && (!o.developer || [VIaDeveloperMode isDeveloperBuild])) out.push_back(o);
    return out;
}

- (NSString*)watched {
    NSMutableString* s = [NSMutableString stringWithFormat:@"%ld", (long)VIaConsole.state];
    for (const Option& o : [self shown]) [s appendFormat:@"|%@", ns_of([VIaSettings.shared valueOf:o.key])];
    return s;
}

- (void)rebuild {
    const std::vector<Option> shown = [self shown];
    const auto changed = std::count_if(shown.begin(), shown.end(), Changed);
    [self resetContentWithTitle:@"Settings" subtitle:changed ? [NSString stringWithFormat:@"%ld changed", (long)changed] : @"All as recommended for the two phones" logo:NO];
    VIaCardView* card = nil;
    std::string group;
    for (const Option& o : shown) {
        if (!card || (!_quick && o.group != group)) {
            group = o.group;
            card = [[VIaCardView alloc] initWithTitle:_quick ? nil : ns_of(group) symbol:_quick ? nil : [self symbolOf:group]];
            [self.content addArrangedSubview:card];
        } else {
            [card.stack addArrangedSubview:[VIaRows separator]];
        }
        [card.stack addArrangedSubview:VIaOptionRow(o, !_quick)];
    }
    if ([VIaDeveloperMode isDeveloperBuild] && !_quick) {
        VIaCardView* menu = [[VIaCardView alloc] initWithTitle:@"Programming menu" symbol:@"chevron.left.forwardslash.chevron.right"];
        [menu.stack addArrangedSubview:VIaProgrammingMenuChoice(YES)];
        [self.content addArrangedSubview:menu];
    }
    if (changed && !_quick)
        [self.content addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Use the recommended settings" symbol:@"arrow.counterclockwise" style:VIaButtonStyleSecondary
                                                                     tapped:^(UIView*) { [VIaSettings.shared setUsual]; }]];
    [self.content addArrangedSubview:[VIaRows caption:@"A running game takes the frame rate, its own graphics and the statistics at once. The others count from its next start."]];
}

- (NSString*)symbolOf:(const std::string&)group {
    if (group == "Picture") return @"display";
    if (group == "Game") return @"gamecontroller";
    if (group == "Phone") return @"iphone";
    return @"hammer";
}

@end
