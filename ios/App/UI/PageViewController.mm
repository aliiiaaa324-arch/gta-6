#import "PageViewController.h"

#import "Console.h"

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

// The names of a page's sections, one under the other.
@interface VIaSectionList : UIScrollView
@property(nonatomic, copy) NSArray<NSString*>* names;
@property(nonatomic) NSInteger chosen;
@property(nonatomic, copy) void (^changed)(NSInteger i);
@end

@implementation VIaSectionList {
    NSMutableArray<UIButton*>* _buttons;
    CGFloat _revealedIn;  // the height the chosen name was last brought into view for
}

- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    self.showsVerticalScrollIndicator = NO;
    self.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    _buttons = [NSMutableArray new];
    return self;
}

- (void)setNames:(NSArray<NSString*>*)names {
    if ([names isEqualToArray:_names]) return;
    _names = [names copy];
    for (UIButton* b in _buttons) [b removeFromSuperview];
    [_buttons removeAllObjects];
    __weak VIaSectionList* weak = self;
    [_names enumerateObjectsUsingBlock:^(NSString* name, NSUInteger i, BOOL*) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeCustom];
        b.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeading;
        b.layer.cornerRadius = U(10.5);
        b.layer.cornerCurve = kCACornerCurveContinuous;
        b.accessibilityLabel = name;
        [b addAction:[UIAction actionWithHandler:^(UIAction*) {
            weak.chosen = static_cast<NSInteger>(i);
            weak.changed(weak.chosen);
        }] forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:b];
        [self->_buttons addObject:b];
    }];
    [self showChosen];
    [self setNeedsLayout];
}

- (void)setChosen:(NSInteger)chosen {
    _chosen = chosen;
    _revealedIn = 0;
    [self showChosen];
    [self setNeedsLayout];
}

- (void)showChosen {
    [_buttons enumerateObjectsUsingBlock:^(UIButton* b, NSUInteger i, BOOL*) {
        const BOOL on = static_cast<NSInteger>(i) == self->_chosen;
        UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
        c.contentInsets = NSDirectionalEdgeInsetsMake(0, U(13), 0, U(8));
        c.background.backgroundColor = UIColor.clearColor;
        c.attributedTitle = [VIaTheme heading:self->_names[i] size:U(13) color:on ? UIColor.whiteColor : [VIaTheme hex:0xA9A6B0 alpha:1]];
        c.titleLineBreakMode = NSLineBreakByTruncatingTail;
        b.configuration = c;
        b.backgroundColor = on ? VIaTheme.accentA : UIColor.clearColor;
        b.selected = on;
    }];
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat w = self.bounds.size.width, h = self.bounds.size.height, step = U(31.5);
    [_buttons enumerateObjectsUsingBlock:^(UIButton* b, NSUInteger i, BOOL*) { b.frame = CGRectMake(0, step * i, w, step - U(1)); }];
    self.contentSize = CGSizeMake(w, step * _buttons.count + U(18));
    if (h <= 0 || h == _revealedIn) return;
    _revealedIn = h;
    const CGFloat first = step * _chosen, last = step * (_chosen + 1) + U(18) - h;
    self.contentOffset = CGPointMake(0, MIN(MAX(MIN(MAX(self.contentOffset.y, last), first), 0), MAX(0, self.contentSize.height - h)));
}

@end

@implementation VIaPageViewController {
    UIScrollView* _scroll;
    UIStackView* _content;
    VIaSectionList* _list;
    UIView *_head, *_headEnd, *_listArea;
    UIButton* _close;
    NSInteger _section;
    NSTimer* _watch;
    NSString* _seen;
}

- (UIScrollView*)scroll { return _scroll; }
- (UIStackView*)content { return _content; }
- (NSArray<NSString*>*)sections { return @[]; }
- (void)rebuild {}
- (NSString*)watched { return nil; }

- (NSString*)sectionName {
    NSArray<NSString*>* all = [self sections];
    return _section < static_cast<NSInteger>(all.count) ? all[static_cast<NSUInteger>(_section)] : all.firstObject ?: @"";
}

- (void)openSection:(NSString*)name {
    const NSUInteger i = [[self sections] indexOfObjectPassingTest:^BOOL(NSString* one, NSUInteger, BOOL*) { return [one caseInsensitiveCompare:name] == NSOrderedSame; }];
    if (i == NSNotFound) return;
    _section = static_cast<NSInteger>(i);
    if (!self.isViewLoaded) return;
    _list.chosen = _section;
    [self rebuild];
    _seen = [self watched];
    [_scroll layoutIfNeeded];
    _scroll.contentOffset = CGPointZero;
}

+ (CGFloat)marginOf:(UIView*)view { return MAX(U(27.3), MAX(view.safeAreaInsets.left, view.safeAreaInsets.right) + U(8)); }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    _listArea = [UIView new];  // its lower end fades out, while the list in it scrolls
    CAGradientLayer* fade = [CAGradientLayer layer];
    fade.colors = @[ (id)UIColor.blackColor.CGColor, (id)UIColor.blackColor.CGColor, (id)[UIColor colorWithWhite:0 alpha:0.1].CGColor ];
    fade.locations = @[ @0, @0.88, @1 ];
    _listArea.layer.mask = fade;
    [self.view addSubview:_listArea];
    _scroll = [UIScrollView new];
    _scroll.alwaysBounceVertical = YES;
    _scroll.showsVerticalScrollIndicator = NO;
    _scroll.contentInsetAdjustmentBehavior = UIScrollViewContentInsetAdjustmentNever;
    _scroll.keyboardDismissMode = UIScrollViewKeyboardDismissModeInteractive;
    [_listArea addSubview:_scroll];
    _content = [UIStackView new];
    _content.axis = UILayoutConstraintAxisVertical;
    _content.spacing = U(12);
    _content.translatesAutoresizingMaskIntoConstraints = NO;
    [_scroll addSubview:_content];
    [NSLayoutConstraint activateConstraints:@[
        [_content.topAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.topAnchor],
        [_content.bottomAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.bottomAnchor],
        [_content.leadingAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.leadingAnchor],
        [_content.trailingAnchor constraintEqualToAnchor:_scroll.contentLayoutGuide.trailingAnchor],
        [_content.widthAnchor constraintEqualToAnchor:_scroll.frameLayoutGuide.widthAnchor],
    ]];
    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self selector:@selector(coveredChanged:) name:VIaConsoleDidChange object:nil];
    [center addObserver:self selector:@selector(coveredChanged:) name:UIKeyboardWillChangeFrameNotification object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    if (self.presentingViewController && !self.parentViewController) [self addCloseButton];
    [self rebuild];
    _seen = [self watched];
    __weak VIaPageViewController* weak = self;
    [_watch invalidate];
    _watch = _seen ? [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer*) { [weak lookNow]; }] : nil;
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_watch invalidate];
    _watch = nil;
}

- (void)viewSafeAreaInsetsDidChange {
    [super viewSafeAreaInsetsDidChange];
    [self.view setNeedsLayout];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const CGSize s = self.view.bounds.size;
    const UIEdgeInsets safe = self.view.safeAreaInsets;
    const CGFloat margin = [VIaPageViewController marginOf:self.view], left = _list ? margin + U(164) : margin;
    CGFloat headHeight = U(35);
    if (UIStackView* lines = [_head isKindOfClass:UIStackView.class] ? static_cast<UIStackView*>(_head) : nil; lines.axis == UILayoutConstraintAxisVertical)
        headHeight = MAX(headHeight, ceil([lines systemLayoutSizeFittingSize:CGSizeMake(s.width - margin - left, 0)
                                               withHorizontalFittingPriority:UILayoutPriorityRequired
                                                     verticalFittingPriority:UILayoutPriorityFittingSizeLevel].height));
    const CGFloat top = safe.top + (_close ? U(52) : _head ? U(44) : U(2)) + headHeight - U(35);
    _list.frame = CGRectMake(margin, safe.top + U(2), U(148), s.height - safe.top - U(2));
    [_list setNeedsLayout];
    _listArea.frame = CGRectMake(left, top, s.width - margin - left, s.height - top);
    [CATransaction begin];
    CATransaction.disableActions = YES;
    _listArea.layer.mask.frame = _listArea.bounds;
    [CATransaction commit];
    _scroll.frame = _listArea.bounds;
    const CGFloat middle = safe.top + (self.parentViewController ? U(17.5) : U(24));
    CGFloat right = s.width - margin;
    if (_close) {
        _close.frame = CGRectMake(right - U(32), middle - U(16), U(32), U(32));
        right -= U(44);
    }
    if (_headEnd) {
        const CGSize e = [_headEnd systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
        _headEnd.frame = CGRectMake(right - e.width, middle - e.height / 2, e.width, e.height);
        right -= e.width + U(20);
    }
    _head.frame = CGRectMake(left, middle - U(17.5), right - left, headHeight);
    [self coveredChanged:nil];
}

// The list scrolls clear of the keyboard, and of the developer console while that stands over its lower end.
- (void)coveredChanged:(NSNotification*)n {
    if (!self.view.window) return;
    static CGRect keyboard;  // of the screen; every page is told of every change of it
    if (NSValue* frame = n.userInfo[UIKeyboardFrameEndUserInfoKey]) keyboard = frame.CGRectValue;
    const CGRect k = [_listArea convertRect:keyboard fromCoordinateSpace:self.view.window.screen.coordinateSpace];
    const CGFloat hidden = CGRectIsEmpty(keyboard) || CGRectGetMinY(k) >= _listArea.bounds.size.height ? 0 : _listArea.bounds.size.height - CGRectGetMinY(k);
    const CGFloat below = MAX(MAX(hidden, [VIaConsole coveredBottomOf:_listArea]) + U(12), self.view.safeAreaInsets.bottom + U(20));
    if (_scroll.contentInset.bottom != below) _scroll.contentInset = UIEdgeInsetsMake(0, 0, below, 0);
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }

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
    [_close setImage:[UIImage systemImageNamed:@"xmark" withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:U(12) weight:UIImageSymbolWeightBold]] forState:UIControlStateNormal];
    _close.tintColor = VIaTheme.textPrimary;
    _close.backgroundColor = VIaTheme.cardRaised;
    _close.layer.cornerRadius = U(16);
    _close.accessibilityLabel = @"Close";
    [self.view addSubview:_close];
    [self.view setNeedsLayout];
}

- (void)share:(id)item from:(UIView*)sender {
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ item ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}

- (void)resetContentWithTitle:(NSString*)title subtitle:(NSString*)subtitle {
    UILabel* t = [UILabel new];
    t.attributedText = [VIaTheme heading:title size:U(20) color:VIaTheme.textPrimary];
    t.accessibilityTraits = UIAccessibilityTraitHeader;
    [t setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [t setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UILabel* s = [VIaRows label:subtitle ?: @"" size:U(11.6) weight:UIFontWeightRegular color:VIaTheme.textSecondary];
    s.numberOfLines = 2;
    UIStackView* head = [[UIStackView alloc] initWithArrangedSubviews:@[ t, s ]];
    head.spacing = U(16);
    head.alignment = UIStackViewAlignmentCenter;
    [self resetContentUnder:head end:nil];
}

- (void)resetContentUnder:(UIView*)head end:(UIView*)end {
    for (UIView* v in [_content.arrangedSubviews copy]) {
        [_content removeArrangedSubview:v];
        [v removeFromSuperview];
    }
    [_head removeFromSuperview];
    [_headEnd removeFromSuperview];
    _head = head;
    _headEnd = end;
    if (head) [self.view addSubview:head];
    if (end) [self.view addSubview:end];
    NSArray<NSString*>* names = [self sections];
    if (names.count && !_list) {
        _list = [VIaSectionList new];
        __weak VIaPageViewController* weak = self;
        _list.changed = ^(NSInteger i) { [weak openSection:[weak sections][static_cast<NSUInteger>(i)]]; };
        [self.view insertSubview:_list atIndex:0];
    }
    if (_section >= static_cast<NSInteger>(names.count)) _section = 0;
    _list.names = names;
    if (_list.chosen != _section) _list.chosen = _section;
    [self.view setNeedsLayout];
}

- (NSArray<UIView*>*)addRows:(NSArray<UIView*>*)rows {
    NSMutableArray<UIView*>* all = [NSMutableArray new];
    for (UIView* row in rows) {
        UIStackView* one = [[UIStackView alloc] initWithArrangedSubviews:@[ [VIaRows separator], row ]];
        one.axis = UILayoutConstraintAxisVertical;
        [all addObject:one];
    }
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:all];
    v.axis = UILayoutConstraintAxisVertical;
    v.translatesAutoresizingMaskIntoConstraints = NO;
    UIView* card = [UIView new];
    [VIaRows makeCard:card];
    card.clipsToBounds = YES;
    [card addSubview:v];
    [NSLayoutConstraint activateConstraints:@[  // the line over the first row in sight is outside the card
        [v.topAnchor constraintEqualToAnchor:card.topAnchor constant:-1], [v.bottomAnchor constraintEqualToAnchor:card.bottomAnchor],
        [v.leadingAnchor constraintEqualToAnchor:card.leadingAnchor constant:U(15)], [v.trailingAnchor constraintEqualToAnchor:card.trailingAnchor constant:-U(15)],
    ]];
    [_content addArrangedSubview:card];
    return all;
}
@end
