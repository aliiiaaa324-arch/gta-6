#import "Console.h"

#include <algorithm>
#include <cmath>

#import "CodeDesk.h"
#import "CodeViewController.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "LogBuffer.h"
#import "Theme.h"

using namespace via::app;

NSNotificationName const VIaConsoleDidChange = @"VIaConsoleDidChange";

static NSString* const kStateKey = @"via.console.state";
static NSString* const kFilterKey = @"via.console.filter";  // 0 all, 1 warnings and errors, 2 errors
static const size_t kLinesOnScreen = 250;
static const size_t kLinesCopied = 3000;
static NSString* const kCodeScheme = @"via-code";  // of the links in the list: the rest is a place in _links

@interface VIaConsoleView : UIView <UITextViewDelegate, UITextFieldDelegate>
- (void)stateChanged;
- (void)run:(NSString*)typed;
@property(nonatomic, readonly) UIView* panel;
@property(nonatomic, readonly) BOOL docked;  // the list stands at the lower end of the screen
@end

static __weak VIaConsoleView* gView;
static VIaConsoleState gState = VIaConsoleOff;
static BOOL gSmall;

static VIaConsoleState Seen() { return gState == VIaConsoleShown && gSmall ? VIaConsoleButton : gState; }
static void PostChange() { [NSNotificationCenter.defaultCenter postNotificationName:VIaConsoleDidChange object:nil]; }

@implementation VIaConsole
+ (VIaConsoleState)state { return gState; }
+ (void)setState:(VIaConsoleState)state {
    if (![VIaDeveloperMode isDeveloperBuild] || state == gState) return;
    gState = state;
    [NSUserDefaults.standardUserDefaults setInteger:state forKey:kStateKey];
    [gView stateChanged];
    PostChange();
}
+ (BOOL)small { return gSmall; }
+ (void)setSmall:(BOOL)small {
    if (small == gSmall) return;
    gSmall = small;
    [gView stateChanged];
    PostChange();
}
+ (CGFloat)coveredBottomOf:(UIView*)view {
    VIaConsoleView* v = gView;
    if (!v || Seen() != VIaConsoleShown || !v.docked || !view.window) return 0;
    return MAX(0, CGRectGetMaxY(view.bounds) - CGRectGetMinY([v.panel convertRect:v.panel.bounds toView:view]));
}
#if TARGET_OS_SIMULATOR
+ (void)runCommand:(NSString*)typed { [gView run:typed]; }
#endif
@end

@implementation VIaConsoleView {
    UIView* _panel;
    UIView* _header;
    UISegmentedControl* _filter;
    UITextView* _text;
    UITextField* _command;
    UIScrollView* _suggestions;
    NSLayoutConstraint* _suggestionsHeight;
    UIButton* _copy;
    UIButton* _newer;
    UIButton* _bubble;
    UILabel* _badge;
    NSTimer* _timer;
    uint64_t _shownVersion;
    BOOL _following;       // the newest line is kept in view; off while the person reads older ones
    CGFloat _height;       // of the docked list, as a part of the screen
    CGPoint _moved;        // of the floating list, by dragging its header
    CGPoint _bubbleAt[2];  // portrait, landscape, as parts of the screen; negative: the usual place
    CGFloat _keyboardTop;
    CGRect _placed;
    std::vector<CodeRef> _links;
}

- (UIView*)panel { return _panel; }
- (BOOL)docked { return self.bounds.size.height >= self.bounds.size.width; }

static UIButton* IconButton(NSString* symbol, NSString* label, id target, SEL action) {
    UIButton* b = [UIButton buttonWithType:UIButtonTypeSystem];
    [b setImage:[UIImage systemImageNamed:symbol withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:15 weight:UIImageSymbolWeightSemibold]]
        forState:UIControlStateNormal];
    b.tintColor = VIaTheme.textPrimary;
    b.accessibilityLabel = label;
    [b addTarget:target action:action forControlEvents:UIControlEventTouchUpInside];
    [b.widthAnchor constraintEqualToConstant:40].active = YES;
    [b.heightAnchor constraintEqualToConstant:36].active = YES;
    return b;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _height = 0.42;
    _keyboardTop = CGFLOAT_MAX;
    _following = YES;
    _bubbleAt[0] = _bubbleAt[1] = CGPointMake(-1, -1);
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;

    _panel = [UIView new];
    _panel.backgroundColor = [VIaTheme hex:0x05070C alpha:1];
    _panel.layer.cornerRadius = 14;
    _panel.layer.cornerCurve = kCACornerCurveContinuous;
    _panel.layer.borderWidth = 1;
    _panel.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.18].CGColor;
    _panel.clipsToBounds = YES;
    [self addSubview:_panel];

    UILabel* title = [UILabel new];
    title.text = @"Console";
    title.font = [VIaTheme font:15 weight:UIFontWeightBold];
    title.textColor = VIaTheme.textPrimary;
    _copy = IconButton(@"doc.on.doc", @"Copy", self, @selector(copyTapped));
    UIStackView* top = [[UIStackView alloc] initWithArrangedSubviews:@[
        title, [UIView new], IconButton(@"curlybraces", @"Code", self, @selector(codeTapped)), _copy, IconButton(@"trash", @"Clear", self, @selector(clearTapped)),
        IconButton(@"chevron.down.circle.fill", @"Hide", self, @selector(hideTapped))
    ]];
    top.alignment = UIStackViewAlignmentCenter;
    _header = top;
    [_header addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(headerDragged:)]];

    _filter = [[UISegmentedControl alloc] initWithItems:@[ @"All", @"Warnings", @"Errors" ]];
    _filter.selectedSegmentIndex = std::clamp<NSInteger>([NSUserDefaults.standardUserDefaults integerForKey:kFilterKey], 0, 2);
    [_filter addTarget:self action:@selector(filterChanged) forControlEvents:UIControlEventValueChanged];
    [_filter setTitleTextAttributes:@{NSFontAttributeName : [VIaTheme font:12 weight:UIFontWeightSemibold]} forState:UIControlStateNormal];

    _text = [UITextView textViewUsingTextLayoutManager:NO];  // TextKit 1: the end of the text can be scrolled to exactly
    _text.backgroundColor = UIColor.clearColor;
    _text.editable = NO;
    _text.textContainerInset = UIEdgeInsetsMake(4, 6, 8, 6);
    _text.indicatorStyle = UIScrollViewIndicatorStyleWhite;
    _text.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    _text.delegate = self;
    _text.linkTextAttributes = @{NSForegroundColorAttributeName : VIaTheme.accentB, NSUnderlineStyleAttributeName : @(NSUnderlineStyleSingle)};
    _text.accessibilityIdentifier = @"console-text";

    _command = [UITextField new];
    _command.font = [VIaTheme mono:13];
    _command.textColor = VIaTheme.textPrimary;
    _command.tintColor = VIaTheme.accentB;
    _command.backgroundColor = [UIColor colorWithWhite:1 alpha:0.07];
    _command.attributedPlaceholder = [[NSAttributedString alloc] initWithString:@"Command: help, code, set NAME value" attributes:@{NSForegroundColorAttributeName : [UIColor colorWithWhite:1 alpha:0.35]}];
    _command.keyboardType = UIKeyboardTypeASCIICapable;
    _command.autocapitalizationType = UITextAutocapitalizationTypeNone;
    _command.autocorrectionType = UITextAutocorrectionTypeNo;
    _command.spellCheckingType = UITextSpellCheckingTypeNo;
    _command.smartQuotesType = UITextSmartQuotesTypeNo;
    _command.smartDashesType = UITextSmartDashesTypeNo;
    _command.inlinePredictionType = UITextInlinePredictionTypeNo;
    _command.returnKeyType = UIReturnKeyGo;
    _command.clearButtonMode = UITextFieldViewModeWhileEditing;
    _command.accessibilityIdentifier = @"console-command";
    _command.delegate = self;
    [_command addTarget:self action:@selector(suggest) forControlEvents:UIControlEventEditingChanged | UIControlEventEditingDidBegin | UIControlEventEditingDidEnd];
    UILabel* prompt = [UILabel new];
    prompt.text = @"  > ";
    prompt.font = [VIaTheme mono:13];
    prompt.textColor = VIaTheme.accentB;
    _command.leftView = prompt;
    _command.leftViewMode = UITextFieldViewModeAlways;
    _suggestions = [UIScrollView new];
    _suggestions.showsHorizontalScrollIndicator = NO;
    _suggestionsHeight = [_suggestions.heightAnchor constraintEqualToConstant:0];

    for (UIView* v in @[ top, _filter, _text, _suggestions, _command ]) {
        v.translatesAutoresizingMaskIntoConstraints = NO;
        [_panel addSubview:v];
    }
    _newer = [UIButton buttonWithType:UIButtonTypeSystem];
    _newer.backgroundColor = VIaTheme.accentA;
    _newer.tintColor = UIColor.whiteColor;
    _newer.titleLabel.font = [VIaTheme font:12 weight:UIFontWeightBold];
    [_newer setTitle:@"  Newest lines  " forState:UIControlStateNormal];
    _newer.layer.cornerRadius = 14;
    _newer.hidden = YES;
    [_newer addTarget:self action:@selector(newerTapped) forControlEvents:UIControlEventTouchUpInside];
    _newer.translatesAutoresizingMaskIntoConstraints = NO;
    [_panel addSubview:_newer];
    [NSLayoutConstraint activateConstraints:@[
        [top.topAnchor constraintEqualToAnchor:_panel.topAnchor constant:4],
        [top.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor constant:14],
        [top.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor constant:-6],
        [_filter.topAnchor constraintEqualToAnchor:top.bottomAnchor constant:2],
        [_filter.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor constant:10],
        [_filter.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor constant:-10],
        [_filter.heightAnchor constraintEqualToConstant:28],
        [_text.topAnchor constraintEqualToAnchor:_filter.bottomAnchor constant:4],
        [_text.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor],
        [_text.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor],
        [_text.bottomAnchor constraintEqualToAnchor:_suggestions.topAnchor],
        [_suggestions.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor],
        [_suggestions.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor],
        _suggestionsHeight,
        [_command.topAnchor constraintEqualToAnchor:_suggestions.bottomAnchor],
        [_command.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor],
        [_command.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor],
        [_command.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor],
        [_command.heightAnchor constraintEqualToConstant:36],
        [_newer.centerXAnchor constraintEqualToAnchor:_panel.centerXAnchor],
        [_newer.bottomAnchor constraintEqualToAnchor:_text.bottomAnchor constant:-10],
        [_newer.heightAnchor constraintEqualToConstant:28],
    ]];

    _bubble = [UIButton buttonWithType:UIButtonTypeSystem];
    [_bubble setImage:[UIImage systemImageNamed:@"terminal.fill" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:19 weight:UIImageSymbolWeightBold]]
             forState:UIControlStateNormal];
    _bubble.tintColor = UIColor.whiteColor;
    _bubble.backgroundColor = [VIaTheme hex:0x1D2333 alpha:0.95];
    _bubble.bounds = CGRectMake(0, 0, 48, 48);
    _bubble.layer.cornerRadius = 24;
    _bubble.layer.borderWidth = 1;
    _bubble.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.25].CGColor;
    _bubble.accessibilityLabel = @"Show the console";
    [_bubble addTarget:self action:@selector(bubbleTapped) forControlEvents:UIControlEventTouchUpInside];
    [_bubble addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(bubbleDragged:)]];
    [self addSubview:_bubble];
    _badge = [UILabel new];
    _badge.font = [VIaTheme font:11 weight:UIFontWeightBold];
    _badge.textColor = UIColor.whiteColor;
    _badge.textAlignment = NSTextAlignmentCenter;
    _badge.layer.cornerRadius = 9;
    _badge.clipsToBounds = YES;
    [_bubble addSubview:_badge];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(keyboardMoves:) name:UIKeyboardWillChangeFrameNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(codeChanged) name:VIaCodeDeskDidChange object:nil];
    [self stateChanged];
    return self;
}

// Touches beside the list and the button belong to the screen underneath.
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent*)e {
    for (UIView* v in @[ _panel, _bubble ])
        if (!v.hidden && CGRectContainsPoint(v.frame, p)) return YES;
    return NO;
}

- (void)stateChanged {
    _panel.hidden = Seen() != VIaConsoleShown;
    _bubble.hidden = Seen() != VIaConsoleButton;
    if (_panel.hidden) [_command resignFirstResponder];
    [_timer invalidate];
    _timer = nil;
    if (gState == VIaConsoleOff) return;
    _shownVersion = ~0ull;
    _following = YES;
    __weak VIaConsoleView* weak = self;
    _timer = [NSTimer timerWithTimeInterval:0.35 repeats:YES block:^(NSTimer*) { [weak refresh]; }];
    [NSRunLoop.mainRunLoop addTimer:_timer forMode:NSRunLoopCommonModes];
    [self setNeedsLayout];
    [self layoutIfNeeded];
    [self refresh];
}

// ---- places

- (void)keyboardMoves:(NSNotification*)n {
    const CGRect k = [self convertRect:[n.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue] fromView:nil];
    _keyboardTop = CGRectGetHeight(k) > 0 && CGRectGetMinY(k) < CGRectGetMaxY(self.bounds) ? CGRectGetMinY(k) : CGFLOAT_MAX;
    [self setNeedsLayout];
    [UIView animateWithDuration:[n.userInfo[UIKeyboardAnimationDurationUserInfoKey] doubleValue] animations:^{ [self layoutIfNeeded]; }];
}

- (CGFloat)lowerEdge {
    if (_keyboardTop < CGFLOAT_MAX) return _keyboardTop;
    UIViewController* root = self.window.rootViewController;
    if ([root isKindOfClass:UITabBarController.class] && !root.presentedViewController) {
        UITabBar* bar = ((UITabBarController*)root).tabBar;
        if (!bar.hidden && bar.window) return CGRectGetMinY([bar convertRect:bar.bounds toView:self]);
    }
    return self.bounds.size.height - self.safeAreaInsets.bottom;
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGSize s = self.bounds.size;
    const UIEdgeInsets safe = self.safeAreaInsets;
    CGRect p;
    if (self.docked) {
        const CGFloat bottom = [self lowerEdge] - 6;
        const CGFloat h = std::clamp<CGFloat>(s.height * _height, 150, MAX(150, bottom - safe.top - 8));
        p = CGRectMake(8, bottom - h, s.width - 16, h);
    } else {
        // Over the game: between the touch controls, which keep to the sides and the lower end.
        const BOOL typing = _keyboardTop < CGFLOAT_MAX;
        const CGFloat w = MIN(s.width * 0.58, 560), h = typing ? MIN(s.height * 0.5, _keyboardTop - 6) : s.height * 0.5;
        p = CGRectMake((s.width - w) / 2 + _moved.x, 60 + _moved.y, w, h);
        p.origin.x = std::clamp<CGFloat>(p.origin.x, 0, MAX(0, s.width - w));
        p.origin.y = std::clamp<CGFloat>(p.origin.y, 0, MAX(0, typing ? _keyboardTop - h : s.height - 80));
    }
    _panel.frame = p;
    CGPoint at = _bubbleAt[self.docked ? 0 : 1];
    if (at.x < 0) at = self.docked ? CGPointMake((s.width - 40) / s.width, ([self lowerEdge] - 40) / s.height) : CGPointMake(0.5, 28 / s.height);
    _bubble.center = CGPointMake(std::clamp<CGFloat>(at.x * s.width, 28, s.width - 28), std::clamp<CGFloat>(at.y * s.height, 28, MIN(s.height, _keyboardTop) - 28));
    if (!CGRectEqualToRect(p, _placed)) {
        _placed = p;
        dispatch_async(dispatch_get_main_queue(), ^{ PostChange(); });
        if (_following) dispatch_async(dispatch_get_main_queue(), ^{ [self scrollToEnd]; });
    }
}

- (void)headerDragged:(UIPanGestureRecognizer*)g {
    const CGPoint d = [g translationInView:self];
    [g setTranslation:CGPointZero inView:self];
    if (self.docked) _height = std::clamp<CGFloat>(_height - d.y / self.bounds.size.height, 0.15, 0.85);
    else _moved = CGPointMake(_moved.x + d.x, _moved.y + d.y);
    [self setNeedsLayout];
}

- (void)bubbleDragged:(UIPanGestureRecognizer*)g {
    const CGPoint d = [g translationInView:self];
    [g setTranslation:CGPointZero inView:self];
    const CGSize s = self.bounds.size;
    _bubbleAt[self.docked ? 0 : 1] = CGPointMake((_bubble.center.x + d.x) / s.width, (_bubble.center.y + d.y) / s.height);
    [self setNeedsLayout];
}

// ---- lines

- (LogLevel)wanted { return static_cast<LogLevel>(std::clamp<NSInteger>(_filter.selectedSegmentIndex, 0, 2)); }

static NSString* Count(uint64_t n) { return n > 9999 ? @"9999+" : [NSString stringWithFormat:@"%llu", n]; }

- (void)refresh {
    const uint64_t version = VIaLogStore().version();
    if (version == _shownVersion) return;
    const LogStore::Counts c = VIaLogStore().counts();
    if (Seen() == VIaConsoleButton) {
        _shownVersion = version;
        const uint64_t n = c.errors ? c.errors : c.warnings;
        _badge.hidden = n == 0;
        _badge.backgroundColor = c.errors ? VIaTheme.bad : VIaTheme.warn;
        _badge.text = n > 99 ? @"99+" : Count(n);
        const CGFloat w = MAX(18, _badge.intrinsicContentSize.width + 8);
        _badge.frame = CGRectMake(48 - w * 0.6, -5, w, 18);
        return;
    }
    [_filter setTitle:c.warnings ? [@"Warnings " stringByAppendingString:Count(c.warnings)] : @"Warnings" forSegmentAtIndex:1];
    [_filter setTitle:c.errors ? [@"Errors " stringByAppendingString:Count(c.errors)] : @"Errors" forSegmentAtIndex:2];
    _newer.hidden = _following;
    if (!_following || _text.selectedRange.length) return;  // the person is reading or selecting: the text stays as it is
    _shownVersion = version;
    _text.attributedText = [self linesAsText];
    [self scrollToEnd];
}

- (NSAttributedString*)linesAsText {
    static NSDictionary* styles[3];
    static NSDictionary* dim;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSMutableParagraphStyle* p = [NSMutableParagraphStyle new];
        p.headIndent = 14;
        p.paragraphSpacing = 2;
        p.lineBreakMode = NSLineBreakByCharWrapping;
        UIColor* colors[3] = {[UIColor colorWithWhite:1 alpha:0.72], VIaTheme.warn, VIaTheme.bad};
        for (int i = 0; i < 3; ++i)
            styles[i] = @{NSFontAttributeName : [VIaTheme mono:11], NSForegroundColorAttributeName : colors[i], NSParagraphStyleAttributeName : p};
        dim = @{NSFontAttributeName : [VIaTheme mono:11], NSForegroundColorAttributeName : [UIColor colorWithWhite:1 alpha:0.42], NSParagraphStyleAttributeName : p};
    });
    static NSString* const marks[3] = {@"  ", @"! ", @"X "};
    NSMutableAttributedString* out = [NSMutableAttributedString new];
    const auto lines = VIaLogStore().newest([self wanted], kLinesOnScreen);
    const KnownCode known = [VIaCodeDesk.shared known];
    _links.clear();
    for (const LogEntry& e : lines) {
        const int level = static_cast<int>(e.level);
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:marks[level] attributes:styles[level]]];
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:@((clock_text(e.time_ms) + " " + log_source_tag(e.source)).c_str()) attributes:dim]];
        NSString* text = @(e.text.c_str()) ?: @"(not text)";
        if (e.repeats > 1) text = [text stringByAppendingFormat:@"  (x%u)", e.repeats];
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:text attributes:styles[level]]];
        if (const CodeRef ref = e.level >= LogLevel::Warning ? code_ref(e.text, known) : CodeRef(); ref.kind != CodeRef::Kind::None) {
            NSMutableDictionary* link = [styles[level] mutableCopy];
            link[NSLinkAttributeName] = [NSURL URLWithString:[NSString stringWithFormat:@"%@:%zu", kCodeScheme, _links.size()]];
            NSString* where = ref.line ? [NSString stringWithFormat:@", line %zu", ref.line] : @"";
            [out appendAttributedString:[[NSAttributedString alloc] initWithString:@"  " attributes:styles[level]]];
            [out appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"Open %@%@", ns_of(ref.name), where] attributes:link]];
            _links.push_back(ref);
        }
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:@"\n" attributes:styles[level]]];
    }
    if (lines.empty()) {
        NSString* none = [self wanted] == LogLevel::Error ? @"No errors so far" : [self wanted] == LogLevel::Warning ? @"No warnings or errors so far" : @"Nothing yet";
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:none attributes:dim]];
    }
    return out;
}

- (void)scrollToEnd {
    [_text.layoutManager ensureLayoutForTextContainer:_text.textContainer];
    [_text layoutIfNeeded];
    _text.contentOffset = CGPointMake(0, MAX(0, _text.contentSize.height - _text.bounds.size.height));
}

- (void)scrollViewWillBeginDragging:(UIScrollView*)s { _following = NO; }
- (void)scrollViewDidEndDragging:(UIScrollView*)s willDecelerate:(BOOL)more {
    if (!more) [self scrollEnded];
}
- (void)scrollViewDidEndDecelerating:(UIScrollView*)s { [self scrollEnded]; }
- (void)scrollEnded {
    _following = _text.contentOffset.y + _text.bounds.size.height >= _text.contentSize.height - 30;
    _newer.hidden = _following;
}

- (UIAction*)textView:(UITextView*)t primaryActionForTextItem:(UITextItem*)item defaultAction:(UIAction*)usual {
    if (![item.link.scheme isEqualToString:kCodeScheme]) return usual;
    const size_t i = static_cast<size_t>(item.link.resourceSpecifier.integerValue);
    if (i >= _links.size()) return nil;
    const CodeRef ref = _links[i];
    return [UIAction actionWithHandler:^(UIAction*) { [VIaCodeScreens openCode:ref]; }];
}
- (UITextItemMenuConfiguration*)textView:(UITextView*)t menuConfigurationForTextItem:(UITextItem*)item defaultMenu:(UIMenu*)menu {
    return [item.link.scheme isEqualToString:kCodeScheme] ? nil : [UITextItemMenuConfiguration configurationWithMenu:menu];
}

// ---- commands

- (void)codeTapped { [VIaCodeScreens openList:nil]; }
- (void)codeChanged {
    if (Seen() == VIaConsoleShown) _shownVersion = ~0ull;  // other lines have links now
}

- (void)suggest {
    for (UIView* v in _suggestions.subviews) [v removeFromSuperview];
    std::vector<std::string> may;
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    if (_command.editing) may = completions(std_of(_command.text), [desk settingNames], [desk codeNames], 12);
    CGFloat x = 6;
    for (const std::string& line : may) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeSystem];
        [b setTitle:ns_of(line) forState:UIControlStateNormal];
        b.titleLabel.font = [VIaTheme mono:12];
        b.tintColor = VIaTheme.textPrimary;
        b.backgroundColor = [UIColor colorWithWhite:1 alpha:0.12];
        b.layer.cornerRadius = 6;
        __weak VIaConsoleView* weak = self;
        [b addAction:[UIAction actionWithHandler:^(UIAction*) { [weak take:ns_of(line)]; }] forControlEvents:UIControlEventTouchUpInside];
        const CGFloat w = std::ceil([b sizeThatFits:CGSizeMake(CGFLOAT_MAX, 28)].width) + 16;
        b.frame = CGRectMake(x, 3, w, 28);
        x += w + 6;
        [_suggestions addSubview:b];
    }
    _suggestions.contentSize = CGSizeMake(x, 34);
    _suggestions.contentOffset = CGPointZero;
    _suggestionsHeight.constant = may.empty() ? 0 : 34;
}

- (void)take:(NSString*)line {
    _command.text = line;
    [self suggest];
}

- (BOOL)textFieldShouldReturn:(UITextField*)f {
    NSString* typed = f.text;
    f.text = @"";
    [self suggest];
    [self run:typed];
    return NO;
}

- (void)run:(NSString*)typed {
    using Command = ConsoleCommand::Kind;
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const ConsoleCommand c = parse_command(std_of(typed));
    if (c.kind == Command::Nothing) return;
    if (c.kind == Command::Clear) return [self clearTapped];
    if (c.kind == Command::Copy) return [self copyTapped];
    if (c.kind != Command::Code && _filter.selectedSegmentIndex != 0) {  // the answers are ordinary lines
        _filter.selectedSegmentIndex = 0;
        [self filterChanged];
    }
    [VIaLog add:@"> %@", typed];
    switch (c.kind) {
        case Command::Set:
        case Command::Unset: [self change:c]; break;
        case Command::Settings: {
            const std::vector<Setting> set = desk.settings;
            for (const Setting& s : set) [VIaLog add:@"%@ = %@", ns_of(s.name), ns_of(s.value)];
            if (set.empty()) [VIaLog add:@"No setting is set: the engine uses its own values"];
            break;
        }
        case Command::Names: {
            const std::vector<std::string> found = matching([desk settingNames], c.name, 60);
            for (const std::string& n : found) [VIaLog add:@"%@", ns_of(n)];
            if (found.empty()) [VIaLog add:@"The engine in this app reads no setting with \"%@\" in its name", ns_of(c.name)];
            break;
        }
        case Command::Code: [self openCode:c.name]; break;
        case Command::Check: [desk checkChanged]; break;
        case Command::Missing: [desk listMissing]; break;
        case Command::Unknown: [VIaLog warn:@"\"%@\" is not a command: help lists them", ns_of(c.name)]; break;
        default:
            for (NSString* line in @[
                     @"code NAME: open a shader or a program to change it; code alone opens the list", @"set NAME value: set one of the engine's settings (NAME = value does the same)",
                     @"unset NAME: leave it to the engine again", @"settings: the settings that are set", @"names TEXT: the settings the engine reads with TEXT in their name",
                     @"check: ask the Metal compiler about everything you changed", @"missing: what the running game leaves out of the picture right now", @"clear, copy: empty or copy this list"
                 ])
                [VIaLog add:@"%@", line];
    }
    [self redraw];
}

- (void)change:(const ConsoleCommand&)c {
    VIaCodeDesk* desk = VIaCodeDesk.shared;
    const CodeRef settings{CodeRef::Kind::Setting, "", 0};
    std::string text, error;
    const bool set = c.kind == ConsoleCommand::Kind::Set;
    bool ok = [desk readCurrent:settings text:&text error:&error];
    if (set)
        for (const CodeNote& n : parse_settings(c.name + " = " + c.value, [desk settingNames]).notes) {
            if (n.error) return [VIaLog error:@"%@", ns_of(n.text)];
            [VIaLog warn:@"%@", ns_of(n.text)];
        }
    const std::string changed = set ? with_setting(text, c.name, c.value) : without_setting(text, c.name);
    if (changed == text) return [VIaLog add:set ? @"%@ has that value already" : @"%@ is not set", ns_of(c.name)];
    ok = ok && [desk save:settings text:changed compiles:YES error:&error];
    if (!ok) [VIaLog error:@"The settings were not saved: %@", ns_of(error)];
    else if (set) [VIaLog add:@"%@ = %@, %@", ns_of(c.name), ns_of(c.value), [desk whenUsed:settings.kind]];
    else [VIaLog add:@"%@ is left to the engine, %@", ns_of(c.name), [desk whenUsed:settings.kind]];
}

- (void)openCode:(const std::string&)name {
    const KnownCode known = [VIaCodeDesk.shared known];
    [_command resignFirstResponder];
    if (known.program(name)) [VIaCodeScreens openCode:{CodeRef::Kind::Program, name, 0}];
    else if (known.shader(name)) [VIaCodeScreens openCode:{CodeRef::Kind::Shader, name, 0}];
    else [VIaCodeScreens openList:ns_of(name)];
}

// ---- controls

- (void)redraw {
    _following = YES;
    _text.selectedRange = NSMakeRange(0, 0);
    _shownVersion = ~0ull;
    [self refresh];
}
- (void)filterChanged {
    [NSUserDefaults.standardUserDefaults setInteger:_filter.selectedSegmentIndex forKey:kFilterKey];
    [self redraw];
}
- (void)newerTapped { [self redraw]; }
- (void)clearTapped {
    VIaLogStore().clear();
    [self redraw];
}
- (void)hideTapped { VIaConsole.state = VIaConsoleButton; }
- (void)bubbleTapped {
    VIaConsole.small = NO;
    VIaConsole.state = VIaConsoleShown;
}
- (void)copyTapped {
    UIPasteboard.generalPasteboard.string = @(format_entries(VIaLogStore().newest([self wanted], kLinesCopied)).c_str()) ?: @"";
    UIImage* before = [_copy imageForState:UIControlStateNormal];
    _copy.enabled = NO;
    [_copy setImage:[UIImage systemImageNamed:@"checkmark"] forState:UIControlStateNormal];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        [self->_copy setImage:before forState:UIControlStateNormal];
        self->_copy.enabled = YES;
    });
}
@end

@implementation VIaConsoleWindow {
    VIaConsoleView* _console;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        gState = static_cast<VIaConsoleState>(std::clamp<NSInteger>([NSUserDefaults.standardUserDefaults integerForKey:kStateKey], VIaConsoleShown, VIaConsoleOff));
        VIaConsoleView* v = [[VIaConsoleView alloc] initWithFrame:self.bounds];
        v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        gView = v;
        [self addSubview:v];
        _console = v;
    }
    return self;
}

- (void)didAddSubview:(UIView*)v {
    [super didAddSubview:v];
    if (!_console || v == _console) return;
    [self raiseConsole];
    dispatch_async(dispatch_get_main_queue(), ^{ [self raiseConsole]; });  // the presented controller is known by then
}

- (void)willRemoveSubview:(UIView*)v {
    [super willRemoveSubview:v];
    if (_console && v != _console) dispatch_async(dispatch_get_main_queue(), ^{ [self raiseConsole]; });
}

- (void)raiseConsole {
    UIView* dialog = nil;
    for (UIViewController* vc = self.rootViewController.presentedViewController; vc && !dialog; vc = vc.presentedViewController) {
        if ([NSStringFromClass(vc.class) hasPrefix:@"VIa"]) continue;
        UIView* v = vc.viewIfLoaded;
        while (v && v.superview != self) v = v.superview;
        dialog = v;
    }
    NSArray<UIView*>* views = self.subviews;
    if (dialog) {
        if ([views indexOfObject:_console] > [views indexOfObject:dialog]) [self insertSubview:_console belowSubview:dialog];
    } else if (views.lastObject != _console) {
        [self bringSubviewToFront:_console];
    }
    [_console setNeedsLayout];
}
@end
