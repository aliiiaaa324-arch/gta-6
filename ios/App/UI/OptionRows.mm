#import "OptionRows.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "Settings.h"

using via::app::ns_of;
using via::app::Option;
using via::app::std_of;

static UITextField* FieldOf(const Option& o) {
    UITextField* t = [UITextField new];
    t.text = ns_of([VIaSettings.shared valueOf:o.key]);
    t.placeholder = o.usual.empty() ? @"None" : ns_of(o.usual);
    t.font = [VIaTheme mono:15 * VIaTheme.unit];
    t.textColor = VIaTheme.textPrimary;
    t.backgroundColor = VIaTheme.background;
    t.layer.borderWidth = 1;
    t.layer.borderColor = VIaTheme.border.CGColor;
    t.leftView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 12, 1)];
    t.leftViewMode = UITextFieldViewModeAlways;
    t.autocorrectionType = UITextAutocorrectionTypeNo;
    t.autocapitalizationType = UITextAutocapitalizationTypeNone;
    t.spellCheckingType = UITextSpellCheckingTypeNo;
    t.smartQuotesType = UITextSmartQuotesTypeNo;
    t.smartDashesType = UITextSmartDashesTypeNo;
    t.keyboardType = UIKeyboardTypeASCIICapable;
    t.returnKeyType = UIReturnKeyDone;
    t.accessibilityLabel = ns_of(o.title);
    [t.heightAnchor constraintEqualToConstant:38 * VIaTheme.unit].active = YES;
    [t.widthAnchor constraintEqualToConstant:170 * VIaTheme.unit].active = YES;
    const std::string key = o.key;
    [t addAction:[UIAction actionWithHandler:^(UIAction* a) { [(UITextField*)a.sender resignFirstResponder]; }] forControlEvents:UIControlEventEditingDidEndOnExit];
    [t addAction:[UIAction actionWithHandler:^(UIAction* a) {
        UITextField* field = a.sender;
        [VIaSettings.shared set:std_of(field.text) of:key];
        field.text = ns_of([VIaSettings.shared valueOf:key]);  // what it takes
    }] forControlEvents:UIControlEventEditingDidEnd];
    return t;
}

UIView* VIaOptionRow(const Option& o, BOOL hint) {
    const std::string key = o.key;
    const std::string value = [VIaSettings.shared valueOf:key];
    NSString* detail = hint ? ns_of(o.hint) : nil;
    switch (o.kind) {
        case Option::Kind::Choice: {
            NSMutableArray<NSString*>* names = [NSMutableArray new];
            NSInteger selected = 0;
            for (const Option::Value& one : o.values) {
                if (one.value == value) selected = static_cast<NSInteger>(names.count);
                [names addObject:ns_of(one.label)];
            }
            return [VIaRows row:ns_of(o.title) detail:detail end:[VIaRows button:names[static_cast<NSUInteger>(selected)] values:names selected:selected changed:^(NSInteger i) {
                [VIaSettings.shared set:via::app::option(key).values[static_cast<size_t>(i)].value of:key];
            }]];
        }
        case Option::Kind::Switch:
            return [VIaRows toggle:ns_of(o.title) detail:detail on:value == "on" changed:^(BOOL on) { [VIaSettings.shared set:on ? "on" : "off" of:key]; }];
        case Option::Kind::Text: return [VIaRows row:ns_of(o.title) detail:detail end:FieldOf(o)];
    }
}
