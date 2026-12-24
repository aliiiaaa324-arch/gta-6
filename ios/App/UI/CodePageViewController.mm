#import "CodePageViewController.h"

#import "CodeDesk.h"
#import "CodeViewController.h"
#import "Components.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "DeveloperViewController.h"
#import "DeviceFacts.h"
#import "LogBuffer.h"
#import "SettingsViewController.h"

using namespace via::app;

static const size_t kProblemsShown = 12, kProblemsRead = 100;
static const size_t kLongestProblem = 300;  // characters; the console has the whole line

@implementation VIaCodePageViewController {
    VIaDeveloperViewController* _tests;  // kept, so that its results and a run in progress stay
    NSString* _said;                     // about a fix that was pasted
    BOOL _saidOk;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    for (NSNotificationName name in @[ VIaCodeDeskDidChange, VIaConsoleDidChange, VIaDeveloperModeDidChange ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (NSString*)watched {
    const LogStore::Counts n = VIaLogStore().counts();
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    NSMutableString* s = [NSMutableString stringWithFormat:@"%llu|%llu|%@|%ld|%d|%@", n.errors, n.warnings, desk.shaderNote, (long)VIaConsole.state, [VIaDeveloperMode enabled], _said];
    for (const CodeRef& r : [self changed]) [s appendFormat:@"|%@", Standing(r)];
    return s;
}

- (void)rebuild {
    const LogStore::Counts n = VIaLogStore().counts();
    [self resetContentWithTitle:@"Code" subtitle:[NSString stringWithFormat:@"%llu error%@  ·  %llu warning%@", n.errors, n.errors == 1 ? @"" : @"s",
                                                                            n.warnings, n.warnings == 1 ? @"" : @"s"] logo:NO];
    [self.content addArrangedSubview:[self problemsCard]];
    [self.content addArrangedSubview:[self changesCard]];
    [self.content addArrangedSubview:[self filesCard]];

    VIaCardView* menu = [[VIaCardView alloc] initWithTitle:@"Programming menu" symbol:@"eye"];
    [menu.stack addArrangedSubview:VIaProgrammingMenuChoice(YES)];
    [self.content addArrangedSubview:menu];

    VIaCardView* tests = [[VIaCardView alloc] initWithTitle:@"Internal tests" symbol:@"checkmark.shield"];
    [tests.stack addArrangedSubview:[VIaRows caption:@"Checks of the GPU, the storage, the signature, the code memory and the engine, run on this phone."]];
    __weak VIaCodePageViewController* weak = self;
    if ([VIaDeveloperMode enabled])
        [tests.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Open the tests" symbol:@"play.circle" style:VIaButtonStyleSecondary
                                                                    tapped:^(UIView*) {
            if (UIViewController* root = weak.tabBarController) [weak openTestsOver:root running:NO done:nil];
        }]];
    else
        [tests.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Enter the developer code" symbol:@"key.fill" style:VIaButtonStyleSecondary
                                                                    tapped:^(UIView*) { [VIaDeveloperMode requestUnlockInWindow:weak.view.window]; }]];
    [self.content addArrangedSubview:tests];
}

// `content` as one large button, with what is in `end` beside it.
static UIView* TapRow(UIView* content, NSArray<UIView*>* end, NSString* label, void (^tapped)(void)) {
    UIControl* row = [UIControl new];
    content.userInteractionEnabled = NO;
    UIStackView* all = [[UIStackView alloc] initWithArrangedSubviews:[@[ content ] arrayByAddingObjectsFromArray:end]];
    all.alignment = UIStackViewAlignmentCenter;
    all.spacing = 8;
    all.translatesAutoresizingMaskIntoConstraints = NO;
    [row addSubview:all];
    [NSLayoutConstraint activateConstraints:@[
        [all.topAnchor constraintEqualToAnchor:row.topAnchor], [all.bottomAnchor constraintEqualToAnchor:row.bottomAnchor],
        [all.leadingAnchor constraintEqualToAnchor:row.leadingAnchor], [all.trailingAnchor constraintEqualToAnchor:row.trailingAnchor]
    ]];
    [content setContentHuggingPriority:UILayoutPriorityDefaultLow - 1 forAxis:UILayoutConstraintAxisHorizontal];
    content.isAccessibilityElement = YES;
    content.accessibilityTraits = UIAccessibilityTraitButton;
    content.accessibilityLabel = label;
    [row addAction:[UIAction actionWithHandler:^(UIAction*) { tapped(); }] forControlEvents:UIControlEventTouchUpInside];
    __weak UIView* dimmed = content;
    [row addAction:[UIAction actionWithHandler:^(UIAction*) { dimmed.alpha = 0.5; }] forControlEvents:UIControlEventTouchDown];
    [row addAction:[UIAction actionWithHandler:^(UIAction*) { dimmed.alpha = 1; }] forControlEvents:UIControlEventTouchUpInside | UIControlEventTouchUpOutside | UIControlEventTouchCancel];
    return row;
}

static UIView* Chevron() {
    UIImageView* i = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"chevron.right" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:13 weight:UIImageSymbolWeightSemibold]]];
    i.tintColor = VIaTheme.textSecondary;
    [i setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [i setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    return i;
}

static UIStackView* Column(NSArray<UIView*>* views) {
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:views];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 3;
    return v;
}

static UILabel* Title(NSString* text) {
    UILabel* t = [UILabel new];
    t.text = text;
    t.font = [VIaTheme font:16 weight:UIFontWeightSemibold];
    t.textColor = VIaTheme.textPrimary;
    t.numberOfLines = 0;
    return t;
}

#pragma mark - problems

struct Problem {
    LogEntry entry;  // the newest
    CodeRef ref;
    size_t times = 1;  // that line of code was named
};

static UIView* ProblemRow(const Problem& p) {
    const LogEntry& e = p.entry;
    const std::string line = e.text.substr(0, std::min(e.text.find('\n'), kLongestProblem));
    UILabel* text = [UILabel new];
    text.text = ns_of(line);
    if (!text.text.length) text.text = @"(not text)";
    text.numberOfLines = 6;
    text.font = [VIaTheme mono:12];
    text.textColor = e.level == LogLevel::Error ? VIaTheme.bad : VIaTheme.warn;
    const CodeRef ref = p.ref;
    const bool has_code = ref.kind != CodeRef::Kind::None;
    NSString* source = e.source == LogSource::App ? @"app" : e.source == LogSource::Engine ? @"engine" : @"iOS";
    NSString* times = p.times > 1 ? [NSString stringWithFormat:@"  ·  %zu times", p.times] : @"";
    NSString* place = !has_code ? @"" : [NSString stringWithFormat:@"\nOpen %@%@", ns_of(ref.name), ref.line ? [NSString stringWithFormat:@", line %zu", ref.line] : @""];
    UILabel* where = [VIaRows caption:@""];
    NSMutableAttributedString* s = [[NSMutableAttributedString alloc] initWithString:[NSString stringWithFormat:@"%@  ·  %@%@", ns_of(clock_text(e.time_ms)), source, times]
                                                                          attributes:@{NSForegroundColorAttributeName : VIaTheme.textSecondary}];
    [s appendAttributedString:[[NSAttributedString alloc] initWithString:place attributes:@{NSForegroundColorAttributeName : VIaTheme.accentB, NSFontAttributeName : [VIaTheme font:14 weight:UIFontWeightSemibold]}]];
    where.attributedText = s;
    NSString* whole = ns_of(e.text);
    UIButton* copy = [VIaRows link:@"Copy" tapped:^(UIView* b) {
        UIPasteboard.generalPasteboard.string = [VIaCodeDesk.shared letterAbout:ref text:nil saying:whole];
        UIButtonConfiguration* c = ((UIButton*)b).configuration;
        c.title = @"Copied";
        ((UIButton*)b).configuration = c;
    }];
    copy.accessibilityLabel = @"Copy the problem with its code";
    if (!has_code) {
        UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[ Column(@[ text, where ]), copy ]];
        row.alignment = UIStackViewAlignmentCenter;
        row.spacing = 8;
        return row;
    }
    return TapRow(Column(@[ text, where ]), @[ copy, Chevron() ], [text.text stringByAppendingString:place], ^{ [VIaCodeScreens openCode:ref]; });
}

- (UIView*)problemsCard {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Problems" symbol:@"exclamationmark.triangle"];
    const std::vector<LogEntry> newest = VIaLogStore().newest(LogLevel::Warning, kProblemsRead);
    if (newest.empty()) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK text:@"No errors and no warnings" detail:nil]];
        return card;
    }
    const KnownCode known = [VIaCodeDesk.shared known];
    std::vector<Problem> problems;
    for (auto e = newest.rbegin(); e != newest.rend(); ++e) {
        const CodeRef ref = code_ref(e->text, known);
        const auto same = std::find_if(problems.begin(), problems.end(), [&](const Problem& p) {
            return ref.line && p.ref.kind == ref.kind && p.ref.name == ref.name && p.ref.line == ref.line && p.entry.level == e->level;
        });
        if (same != problems.end()) same->times += e->repeats;
        else if (problems.size() < kProblemsShown) problems.push_back({*e, ref, e->repeats});
    }
    for (size_t i = 0; i < problems.size(); ++i) {
        if (i) [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:ProblemRow(problems[i])];
    }
    UIStackView* buttons = [[UIStackView alloc] initWithArrangedSubviews:@[
        [VIaGradientButton buttonWithTitle:@"Copy all" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary tapped:^(UIView*) {
            UIPasteboard.generalPasteboard.string = ns_of(format_entries(VIaLogStore().newest(LogLevel::Warning, SIZE_MAX)));
        }],
        [VIaGradientButton buttonWithTitle:@"Clear" symbol:@"trash" style:VIaButtonStyleSecondary tapped:^(UIView*) { VIaLogStore().clear(); }],
    ]];
    buttons.spacing = 10;
    buttons.distribution = UIStackViewDistributionFillEqually;
    [card.stack addArrangedSubview:buttons];
    return card;
}

#pragma mark - changes

- (std::vector<CodeRef>)changed {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    std::vector<CodeRef> all = [desk changedCode];
    if (!desk.settings.empty()) all.insert(all.begin(), {CodeRef::Kind::Setting, "", 0});
    return all;
}

// What is changed in a text, and whether it is used.
static NSString* Standing(const CodeRef& ref) {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const CodeChanges& c = [desk changesOf:ref];
    const std::string left_out = [desk stateOf:ref].left_out;
    return [NSString stringWithFormat:@"%@ +%zu \u2212%zu, %@%@", ns_of(ref.name), c.added, c.removed, left_out.empty() ? @"used " : @"not used: ",
                                      left_out.empty() ? [desk whenUsed:ref.kind] : ns_of(left_out)];
}

static UIView* ChangedRow(const CodeRef& ref) {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const CodeChanges& c = [desk changesOf:ref];
    const std::string left_out = [desk stateOf:ref].left_out;
    NSString* name = ref.kind == CodeRef::Kind::Setting ? @"Engine settings" : ns_of(ref.name);
    UILabel* counts = [UILabel new];
    NSMutableAttributedString* s = [[NSMutableAttributedString alloc] initWithString:[NSString stringWithFormat:@"+%zu ", c.added] attributes:@{NSForegroundColorAttributeName : VIaTheme.ok}];
    [s appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"\u2212%zu", c.removed] attributes:@{NSForegroundColorAttributeName : VIaTheme.bad}]];
    counts.font = [VIaTheme mono:14];
    counts.attributedText = s;
    [counts setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [counts setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UILabel* state = [VIaRows caption:left_out.empty() ? [@"Used " stringByAppendingString:[desk whenUsed:ref.kind]] : [@"Not used: " stringByAppendingString:ns_of(left_out)]];
    if (!left_out.empty()) state.textColor = VIaTheme.warn;
    const CodeRef opened = ref;
    return TapRow(Column(@[ Title(name), state ]), @[ counts, Chevron() ], [name stringByAppendingString:@", the changes"], ^{ [VIaCodeScreens openChanges:opened]; });
}

- (UIView*)changesCard {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Changes" symbol:@"plus.forwardslash.minus"];
    const std::vector<CodeRef> changed = [self changed];
    if (changed.empty()) [card.stack addArrangedSubview:[VIaRows caption:@"Nothing is changed. The app and the engine run their own code."]];
    for (const CodeRef& ref : changed) {
        [card.stack addArrangedSubview:ChangedRow(ref)];
        [card.stack addArrangedSubview:[VIaRows separator]];
    }
    __weak VIaCodePageViewController* weak = self;
    [card.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Paste a fix" symbol:@"doc.on.clipboard" style:VIaButtonStyleSecondary tapped:^(UIView*) {
        [weak takeFixes:UIPasteboard.generalPasteboard.string];
    }]];
    UILabel* note = [VIaRows caption:_said ?: @"Copy the answer that has the fix in it, then press this. The app checks the fix, puts it in its place and uses it."];
    if (_said) note.textColor = _saidOk ? VIaTheme.ok : VIaTheme.warn;
    [card.stack addArrangedSubview:note];
    return card;
}

- (void)takeFixes:(NSString*)message {
    __weak VIaCodePageViewController* weak = self;
    [VIaCodeDesk.shared takeFixes:message ?: @"" said:^(NSString* sentence, BOOL ok) {
        VIaCodePageViewController* me = weak;
        if (!me) return;
        me->_said = sentence;
        me->_saidOk = ok;
        [me lookNow];
    }];
}

#pragma mark - files

- (UIView*)filesCard {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Files" symbol:@"folder"];
    const auto row = [&](NSString* title, NSString* detail, void (^open)(void)) {
        if (card.stack.arrangedSubviews.count > 1) [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:TapRow(Column(@[ Title(title), [VIaRows caption:detail] ]), @[ Chevron() ], title, open)];
    };
    const size_t set = desk.settings.size(), programs = desk.programNames.size();
    row(@"Engine settings", set ? [NSString stringWithFormat:@"%zu set", set] : @"None set: the engine uses its own values", ^{ [VIaCodeScreens openCode:{CodeRef::Kind::Setting, "", 0}]; });
    row(@"Shader translator", [NSString stringWithFormat:@"%zu scripts that make the game's shaders on this phone", desk.scriptNames.size()], ^{ [VIaCodeScreens openGroup:CodeRef::Kind::Script]; });
    row(@"The engine's GPU code", programs ? [NSString stringWithFormat:@"%zu programs", programs] : @"This build of the app has no engine", ^{ [VIaCodeScreens openGroup:CodeRef::Kind::Program]; });
    row(@"The game's shaders", desk.shaderNote, ^{ [VIaCodeScreens openGroup:CodeRef::Kind::Shader]; });
    return card;
}

#pragma mark - tests

- (void)openTestsOver:(UIViewController*)root running:(BOOL)runAll done:(void (^)(void))done {
    if (![VIaDeveloperMode enabled]) return;
    if (!_tests) {
        _tests = [VIaDeveloperViewController new];
        _tests.modalPresentationStyle = UIModalPresentationFullScreen;
    }
    if (_tests.presentingViewController) return;
    VIaDeveloperViewController* tests = _tests;
    [root presentViewController:tests animated:YES completion:^{
        if (runAll) [tests runAllTestsThen:done];
    }];
}

@end
