#import "OptionRows.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "Settings.h"

using via::app::ns_of;
using via::app::Option;
using via::app::std_of;

static UILabel* TitleOf(const Option& o) {
    UILabel* l = [UILabel new];
    l.text = ns_of(o.title);
    l.font = [VIaTheme font:16 weight:UIFontWeightSemibold];
    l.textColor = VIaTheme.textPrimary;
    return l;
}

static UITextField* FieldOf(const Option& o) {
    UITextField* t = [UITextField new];
    t.text = ns_of([VIaSettings.shared valueOf:o.key]);
    t.placeholder = o.usual.empty() ? @"None" : ns_of(o.usual);
    t.font = [VIaTheme mono:15];
    t.textColor = VIaTheme.textPrimary;
    t.backgroundColor = VIaTheme.background;
    t.layer.cornerRadius = 10;
    t.layer.borderWidth = 1;
    t.layer.borderColor = VIaTheme.stroke.CGColor;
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
    [t.heightAnchor constraintEqualToConstant:42].active = YES;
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
    UIStackView* v = [UIStackView new];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 8;
    switch (o.kind) {
        case Option::Kind::Choice: {
            NSMutableArray<NSString*>* names = [NSMutableArray new];
            NSInteger selected = 0;
            for (const Option::Value& one : o.values) {
                if (one.value == value) selected = static_cast<NSInteger>(names.count);
                [names addObject:ns_of(one.label)];
            }
            [v addArrangedSubview:TitleOf(o)];
            [v addArrangedSubview:[VIaRows choice:names selected:selected changed:^(NSInteger i) {
                [VIaSettings.shared set:via::app::option(key).values[static_cast<size_t>(i)].value of:key];
            }]];
            break;
        }
        case Option::Kind::Switch: {
            [v addArrangedSubview:[VIaRows toggle:ns_of(o.title) on:value == "on" changed:^(BOOL on) { [VIaSettings.shared set:on ? "on" : "off" of:key]; }]];
            break;
        }
        case Option::Kind::Text:
            [v addArrangedSubview:TitleOf(o)];
            [v addArrangedSubview:FieldOf(o)];
            break;
    }
    if (hint) [v addArrangedSubview:[VIaRows caption:ns_of(o.hint)]];
    return v;
}
