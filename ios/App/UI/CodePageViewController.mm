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

static const size_t kProblemsShown = 12;
static const size_t kLongestProblem = 300;  // characters; the console has the whole line

@implementation VIaCodePageViewController {
    VIaDeveloperViewController* _tests;  // kept, so that its results and a run in progress stay
}

- (void)viewDidLoad {
    [super viewDidLoad];
    for (NSNotificationName name in @[ VIaCodeDeskDidChange, VIaConsoleDidChange, VIaDeveloperModeDidChange ])
        [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:name object:nil];
}

- (NSString*)watched {
    const LogStore::Counts n = VIaLogStore().counts();
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    NSMutableString* s = [NSMutableString stringWithFormat:@"%llu|%llu|%zu|%@|%ld|%d", n.errors, n.warnings, desk.settings.size(), desk.shaderNote, (long)VIaConsole.state, [VIaDeveloperMode enabled]];
    for (const CodeRef& r : [desk changedCode]) [s appendFormat:@"|%@%@", ns_of(r.name), ns_of([desk stateOf:r].left_out)];
    return s;
}

- (void)rebuild {
    const LogStore::Counts n = VIaLogStore().counts();
    [self resetContentWithTitle:@"Code" subtitle:[NSString stringWithFormat:@"%llu error%@  ·  %llu warning%@", n.errors, n.errors == 1 ? @"" : @"s",
                                                                            n.warnings, n.warnings == 1 ? @"" : @"s"] logo:NO];
    [self.content addArrangedSubview:[self problemsCard]];
    [self.content addArrangedSubview:[self codeCard]];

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

#pragma mark - problems

static UIView* ProblemRow(const LogEntry& e, const KnownCode& known) {
    UILabel* text = [UILabel new];
    text.text = ns_of(e.text.size() > kLongestProblem ? e.text.substr(0, kLongestProblem) : e.text);
    if (!text.text.length) text.text = @"(not text)";
    text.numberOfLines = 6;
    text.font = [VIaTheme mono:12];
    text.textColor = e.level == LogLevel::Error ? VIaTheme.bad : VIaTheme.warn;
    NSString* source = e.source == LogSource::App ? @"app" : e.source == LogSource::Engine ? @"engine" : @"iOS";
    UILabel* where = [VIaRows caption:[NSString stringWithFormat:@"%@  ·  %@%@", ns_of(clock_text(e.time_ms)), source, e.repeats > 1 ? [NSString stringWithFormat:@"  ·  %u times", e.repeats] : @""]];
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:@[ text, where ]];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 4;
    const CodeRef ref = code_ref(e.text, known);
    if (ref.kind == CodeRef::Kind::None) return v;
    NSString* line = ref.line ? [NSString stringWithFormat:@", line %zu", ref.line] : @"";
    UIStackView* end = [[UIStackView alloc] initWithArrangedSubviews:@[
        where, [VIaRows link:[NSString stringWithFormat:@"Open %@%@", ns_of(ref.name), line] tapped:^(UIView*) { [VIaCodeScreens openCode:ref]; }]
    ]];
    end.alignment = UIStackViewAlignmentFirstBaseline;
    [v addArrangedSubview:end];
    return v;
}

- (UIView*)problemsCard {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Problems" symbol:@"exclamationmark.triangle"];
    const std::vector<LogEntry> newest = VIaLogStore().newest(LogLevel::Warning, kProblemsShown);
    if (newest.empty()) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK text:@"No errors and no warnings" detail:nil]];
        return card;
    }
    const KnownCode known = [VIaCodeDesk.shared known];
    for (auto e = newest.rbegin(); e != newest.rend(); ++e) {
        if (e != newest.rbegin()) [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:ProblemRow(*e, known)];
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

#pragma mark - code

static UIView* CodeRow(NSString* title, NSString* detail, NSString* button, void (^tapped)(UIView*)) {
    UILabel* t = [UILabel new];
    t.text = title;
    t.font = [VIaTheme font:16 weight:UIFontWeightSemibold];
    t.textColor = VIaTheme.textPrimary;
    t.numberOfLines = 0;
    UIStackView* texts = [[UIStackView alloc] initWithArrangedSubviews:@[ t, [VIaRows caption:detail] ]];
    texts.axis = UILayoutConstraintAxisVertical;
    texts.spacing = 3;
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[ texts, [VIaRows link:button tapped:tapped] ]];
    row.alignment = UIStackViewAlignmentCenter;
    row.spacing = 8;
    return row;
}

- (UIView*)codeCard {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Change the code" symbol:@"chevron.left.forwardslash.chevron.right"];
    const size_t set = desk.settings.size();
    [card.stack addArrangedSubview:CodeRow(@"Engine settings", set ? [NSString stringWithFormat:@"%zu set", set] : @"None set: the engine uses its own values", @"Open", ^(UIView*) {
        [VIaCodeScreens openCode:{CodeRef::Kind::Setting, "", 0}];
    })];
    [card.stack addArrangedSubview:[VIaRows separator]];
    [card.stack addArrangedSubview:CodeRow(@"GPU code and shaders", [NSString stringWithFormat:@"%zu of the engine  ·  %@", desk.programNames.size(), desk.shaderNote], @"Open", ^(UIView*) {
        [VIaCodeScreens openList:nil];
    })];
    for (const CodeRef& r : [desk changedCode]) {
        const std::string left_out = [desk stateOf:r].left_out;
        const CodeRef ref = r;
        [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:CodeRow(ns_of(r.name), left_out.empty() ? [@"Changed, used " stringByAppendingString:[desk whenUsed:r.kind]] : [@"Changed, not used: " stringByAppendingString:ns_of(left_out)],
                                               @"Edit", ^(UIView*) { [VIaCodeScreens openCode:ref]; })];
    }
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
