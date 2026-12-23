#import "PageViewController.h"

#import "Components.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "Theme.h"

@implementation VIaPageViewController {
    UIScrollView* _scroll;
    UIStackView* _content;
    UIButton* _close;
    NSTimer* _watch;
    NSString* _seen;
}

- (UIScrollView*)scroll { return _scroll; }
- (UIStackView*)content { return _content; }
- (void)rebuild {}
- (NSString*)watched { return nil; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _scroll = [UIScrollView new];
    _scroll.alwaysBounceVertical = YES;
    _scroll.showsVerticalScrollIndicator = NO;
    _scroll.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentAlways;
    _scroll.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_scroll];
    _content = [UIStackView new];
    _content.axis = UILayoutConstraintAxisVertical;
    _content.spacing = 16;
    _content.translatesAutoresizingMaskIntoConstraints = NO;
    [_scroll addSubview:_content];
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [_scroll.topAnchor constraintEqualToAnchor:g.topAnchor],  // not under the status bar: scrolled text must not run into the clock
        [_scroll.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
        [_scroll.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
        [_scroll.trailingAnchor constraintEqualToAnchor:self.view.trailingAnchor],
        [_content.topAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.topAnchor constant:12],
        [_content.bottomAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.bottomAnchor constant:-28],
        [_content.leadingAnchor constraintEqualToAnchor:g.leadingAnchor constant:20],
        [_content.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-20],
    ]];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(makeRoomForConsole) name:VIaConsoleDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    if (self.presentingViewController && !self.tabBarController) [self addCloseButton];
    [self rebuild];
    _seen = [self watched];
    __weak VIaPageViewController* weak = self;
    [_watch invalidate];
    _watch = _seen ? [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer*) { [weak lookNow]; }] : nil;
}

- (void)viewDidAppear:(BOOL)animated {
    [super viewDidAppear:animated];
    [self makeRoomForConsole];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_watch invalidate];
    _watch = nil;
}

- (void)lookNow {
    if (!_watch) return;  // not on screen
    NSString* now = [self watched];
    if ([now isEqualToString:_seen]) return;
    _seen = now;
    [self rebuild];
}

- (void)addCloseButton {
    if (_close) return;
    __weak VIaPageViewController* weak = self;
    _close = [UIButton buttonWithType:UIButtonTypeSystem primaryAction:[UIAction actionWithHandler:^(UIAction*) {
        [weak dismissViewControllerAnimated:YES completion:nil];
    }]];
    [_close setImage:[UIImage systemImageNamed:@"xmark.circle.fill" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:28]] forState:UIControlStateNormal];
    _close.tintColor = VIaTheme.textSecondary;
    _close.accessibilityLabel = @"Close";
    _close.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_close];
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [_close.topAnchor constraintEqualToAnchor:g.topAnchor constant:14],
        [_close.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-18],
        [_close.widthAnchor constraintEqualToConstant:40],
        [_close.heightAnchor constraintEqualToConstant:40],
    ]];
}

- (void)share:(id)item from:(UIView*)sender {
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ item ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}

// The page scrolls clear of the developer console while that stands over its lower end.
- (void)makeRoomForConsole {
    const CGFloat added = self.additionalSafeAreaInsets.bottom;
    const CGFloat own = self.view.safeAreaInsets.bottom - added;
    const CGFloat wanted = MAX(0, [VIaConsole coveredBottomOf:self.view] - own);
    if (wanted != added) self.additionalSafeAreaInsets = UIEdgeInsetsMake(0, 0, wanted, 0);
}

- (void)resetContentWithTitle:(NSString*)title subtitle:(NSString*)subtitle logo:(BOOL)logo {
    for (UIView* v in [_content.arrangedSubviews copy]) {
        [_content removeArrangedSubview:v];
        [v removeFromSuperview];
    }
    UILabel* t = [UILabel new];
    t.text = title;
    t.font = [VIaTheme font:logo ? 30 : 32 weight:UIFontWeightHeavy];
    t.textColor = VIaTheme.textPrimary;
    UILabel* s = nil;
    if (subtitle.length) {
        s = [VIaRows caption:subtitle];
        s.font = [VIaTheme font:14 weight:UIFontWeightMedium];
    }
    UIStackView* texts = [[UIStackView alloc] initWithArrangedSubviews:s ? @[ t, s ] : @[ t ]];
    texts.axis = UILayoutConstraintAxisVertical;
    texts.spacing = 2;
    UIView* header = texts;
    if (logo) {
        [VIaDeveloperMode attachUnlockTo:t];  // seven taps on the first page's title: developer options (DeveloperMode.h)
        UIView* mark = [UIView new];
        mark.layer.cornerRadius = 16;
        mark.layer.cornerCurve = kCACornerCurveContinuous;
        mark.clipsToBounds = YES;
        CAGradientLayer* gl = [CAGradientLayer layer];
        gl.colors = @[ (id)VIaTheme.accentA.CGColor, (id)VIaTheme.accentB.CGColor ];
        gl.startPoint = CGPointMake(0, 0);
        gl.endPoint = CGPointMake(1, 1);
        gl.frame = CGRectMake(0, 0, 56, 56);
        [mark.layer addSublayer:gl];
        UIImageView* icon = [[UIImageView alloc]
            initWithImage:[UIImage systemImageNamed:@"gamecontroller.fill"
                                  withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:26
                                                                                                   weight:UIImageSymbolWeightBold]]];
        icon.tintColor = UIColor.whiteColor;
        icon.contentMode = UIViewContentModeCenter;
        icon.frame = CGRectMake(0, 0, 56, 56);
        [mark addSubview:icon];
        [mark.widthAnchor constraintEqualToConstant:56].active = YES;
        [mark.heightAnchor constraintEqualToConstant:56].active = YES;
        UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ mark, texts ]];
        h.spacing = 14;
        h.alignment = UIStackViewAlignmentCenter;
        header = h;
    }
    [_content addArrangedSubview:header];
    [_content setCustomSpacing:20 afterView:header];
}
@end
