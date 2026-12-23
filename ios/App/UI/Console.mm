#import "Console.h"

#include <algorithm>
#include <cmath>

#import "DeveloperMode.h"
#import "LogBuffer.h"
#import "Theme.h"

using namespace via::app;

NSNotificationName const VIaConsoleDidChange = @"VIaConsoleDidChange";

static NSString* const kStateKey = @"via.console.state";
static NSString* const kFilterKey = @"via.console.filter";  // 0 all, 1 warnings and errors, 2 errors
static const size_t kLinesOnScreen = 250;
static const size_t kLinesCopied = 3000;

@interface VIaConsoleView : UIView <UITextViewDelegate>
- (void)stateChanged;
@property(nonatomic, readonly) UIView* panel;
@property(nonatomic, readonly) BOOL docked;  // the list stands at the lower end of the screen
@end

static __weak VIaConsoleView* gView;
static VIaConsoleState gState = VIaConsoleOff;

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
+ (CGFloat)coveredBottomOf:(UIView*)view {
    VIaConsoleView* v = gView;
    if (!v || gState != VIaConsoleShown || !v.docked || !view.window) return 0;
    return MAX(0, CGRectGetMaxY(view.bounds) - CGRectGetMinY([v.panel convertRect:v.panel.bounds toView:view]));
}
@end

@implementation VIaConsoleView {
    UIView* _panel;
    UIView* _header;
    UISegmentedControl* _filter;
    UITextView* _text;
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
    CGRect _placed;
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
    _following = YES;
    _bubbleAt[0] = _bubbleAt[1] = CGPointMake(-1, -1);
    self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;

    _panel = [UIView new];
    _panel.backgroundColor = [VIaTheme hex:0x05070C alpha:0.93];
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
        title, [UIView new], _copy, IconButton(@"trash", @"Clear", self, @selector(clearTapped)),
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
    _text.accessibilityIdentifier = @"console-text";

    for (UIView* v in @[ top, _filter, _text ]) {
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
        [_text.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor],
        [_newer.centerXAnchor constraintEqualToAnchor:_panel.centerXAnchor],
        [_newer.bottomAnchor constraintEqualToAnchor:_panel.bottomAnchor constant:-10],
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
    _panel.hidden = gState != VIaConsoleShown;
    _bubble.hidden = gState != VIaConsoleButton;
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

- (CGFloat)lowerEdge {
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
        const CGFloat w = MIN(s.width * 0.58, 560), h = s.height * 0.5;
        p = CGRectMake((s.width - w) / 2 + _moved.x, 60 + _moved.y, w, h);
        p.origin.x = std::clamp<CGFloat>(p.origin.x, 0, MAX(0, s.width - w));
        p.origin.y = std::clamp<CGFloat>(p.origin.y, 0, MAX(0, s.height - 80));
    }
    _panel.frame = p;
    CGPoint at = _bubbleAt[self.docked ? 0 : 1];
    if (at.x < 0) at = self.docked ? CGPointMake((s.width - 40) / s.width, ([self lowerEdge] - 40) / s.height) : CGPointMake(0.5, 28 / s.height);
    _bubble.center = CGPointMake(std::clamp<CGFloat>(at.x * s.width, 28, s.width - 28), std::clamp<CGFloat>(at.y * s.height, 28, s.height - 28));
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
    if (gState == VIaConsoleButton) {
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
    for (const LogEntry& e : lines) {
        const int level = static_cast<int>(e.level);
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:marks[level] attributes:styles[level]]];
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:@((clock_text(e.time_ms) + " " + log_source_tag(e.source)).c_str()) attributes:dim]];
        NSString* text = @(e.text.c_str()) ?: @"(not text)";
        if (e.repeats > 1) text = [text stringByAppendingFormat:@"  (x%u)", e.repeats];
        [out appendAttributedString:[[NSAttributedString alloc] initWithString:[text stringByAppendingString:@"\n"] attributes:styles[level]]];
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
- (void)bubbleTapped { VIaConsole.state = VIaConsoleShown; }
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
