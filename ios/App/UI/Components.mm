#import "Components.h"

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

static UIImage* Symbol(NSString* name, CGFloat size, UIImageSymbolWeight weight) {
    return [UIImage systemImageNamed:name withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:size weight:weight]];
}

static UIImageView* SymbolView(NSString* name, CGFloat size, UIColor* tint) {
    UIImageView* i = [[UIImageView alloc] initWithImage:Symbol(name, size, UIImageSymbolWeightSemibold)];
    i.tintColor = tint;
    i.contentMode = UIViewContentModeScaleAspectFit;
    [i setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [i setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    return i;
}

static UIStackView* Stack(UILayoutConstraintAxis axis, CGFloat spacing, NSArray<UIView*>* views) {
    UIStackView* s = [[UIStackView alloc] initWithArrangedSubviews:views];
    s.axis = axis;
    s.spacing = spacing;
    if (axis == UILayoutConstraintAxisHorizontal) s.alignment = UIStackViewAlignmentCenter;
    return s;
}

// A label that keeps its width has one line: with more, the narrow width of an early layout stays for good.
static void KeepWidth(UIView* v) {
    if ([v isKindOfClass:UILabel.class]) ((UILabel*)v).numberOfLines = 1;
    [v setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [v setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
}

@implementation VIaLogo {
    UIImageView* _picture;
    CGFloat _height;
}
- (instancetype)initWithHeight:(CGFloat)height whole:(BOOL)whole {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    _height = height;
    _picture = [[UIImageView alloc] initWithImage:[UIImage imageNamed:whole ? @"Logo" : @"Name"]];
    _picture.contentMode = UIViewContentModeScaleAspectFit;
    [self addSubview:_picture];
    self.isAccessibilityElement = YES;
    self.accessibilityLabel = @VIA_APP_NAME;
    self.accessibilityTraits = UIAccessibilityTraitImage;
    return self;
}
- (CGSize)intrinsicContentSize {
    const CGSize size = _picture.image.size;
    return CGSizeMake(size.height > 0 ? ceil(_height * size.width / size.height) : 0, _height);
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _picture.frame = self.bounds;
}
@end

@implementation VIaCardView {
    UIStackView* _stack;
    NSString* _title;
}
- (NSString*)title { return _title; }
- (instancetype)initWithTitle:(NSString*)title symbol:(NSString*)symbol {
    if ((self = [super initWithFrame:CGRectZero])) {
        _title = [title copy];
        [VIaRows makeCard:self];
        _stack = Stack(UILayoutConstraintAxisVertical, U(9), @[]);
        _stack.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_stack];
        [NSLayoutConstraint activateConstraints:@[
            [_stack.topAnchor constraintEqualToAnchor:self.topAnchor constant:U(12)],
            [_stack.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-U(12)],
            [_stack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:U(14)],
            [_stack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-U(14)],
        ]];
        if (title.length) {
            UILabel* l = [UILabel new];
            l.attributedText = [VIaTheme heading:title size:U(13.5) color:VIaTheme.textPrimary];
            l.accessibilityTraits = UIAccessibilityTraitHeader;
            [_stack addArrangedSubview:symbol ? Stack(UILayoutConstraintAxisHorizontal, U(7), @[ SymbolView(symbol, U(12.5), VIaTheme.accentB), l ]) : l];
        }
    }
    return self;
}
- (UIStackView*)stack { return _stack; }
@end

@implementation VIaButton
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style {
    VIaButton* b = [VIaButton buttonWithType:UIButtonTypeCustom];
    UIColor* fg = style == VIaButtonStyleDestructive ? [VIaTheme hex:0xFF7A8F alpha:1] : UIColor.whiteColor;
    const CGFloat size = U(12.4);
    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.attributedTitle = [VIaTheme heading:title size:size color:fg];
    c.titleLineBreakMode = NSLineBreakByTruncatingTail;
    c.contentInsets = NSDirectionalEdgeInsetsMake(U(6), U(14.5), U(6), U(14.5));
    c.imagePadding = U(7);
    if (symbol) c.image = Symbol(symbol, U(11.5), UIImageSymbolWeightBold);
    c.baseForegroundColor = fg;
    c.imageColorTransformer = ^UIColor*(UIColor*) { return fg; };  // in every state: the button dims itself (setEnabled:)
    c.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
    c.background.backgroundColor = style == VIaButtonStylePrimary ? VIaTheme.accentA : VIaTheme.cardRaised;
    b.configuration = c;
    [b.heightAnchor constraintGreaterThanOrEqualToConstant:U(31)].active = YES;
    b.accessibilityLabel = title;
    return b;
}
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView*))tapped {
    VIaButton* b = [self buttonWithTitle:title symbol:symbol style:style];
    [b addAction:[UIAction actionWithHandler:^(UIAction* a) { tapped(a.sender); }] forControlEvents:UIControlEventTouchUpInside];
    return b;
}
// The configuration measures these letters a little short.
- (CGSize)intrinsicContentSize {
    CGSize s = [super intrinsicContentSize];
    UIButtonConfiguration* c = self.configuration;
    const CGFloat image = c.image ? c.image.size.width + c.imagePadding : 0;
    s.width = MAX(s.width, ceil(c.attributedTitle.size.width) + image + c.contentInsets.leading + c.contentInsets.trailing + 2);
    return s;
}
- (void)setWaiting:(BOOL)waiting {
    _waiting = waiting;
    UIButtonConfiguration* c = self.configuration;
    c.showsActivityIndicator = waiting;
    self.configuration = c;
}
- (void)setEnabled:(BOOL)enabled {
    [super setEnabled:enabled];
    self.alpha = enabled ? 1.0 : 0.45;
}
- (void)setHighlighted:(BOOL)highlighted {
    [super setHighlighted:highlighted];
    self.alpha = !self.enabled ? 0.45 : highlighted ? 0.7 : 1;
}
@end

@implementation VIaPills {
    NSMutableArray<UIButton*>* _buttons;
    NSMutableDictionary<NSNumber*, NSNumber*>* _counts;
    UIStackView* _row;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    _chosen = -1;
    _buttons = [NSMutableArray new];
    _counts = [NSMutableDictionary new];
    _row = Stack(UILayoutConstraintAxisHorizontal, U(3), @[]);
    _row.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_row];
    [NSLayoutConstraint activateConstraints:@[
        [_row.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:U(2.5)], [_row.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-U(2.5)],
        [_row.topAnchor constraintEqualToAnchor:self.topAnchor constant:U(2.5)], [_row.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-U(2.5)],
    ]];
    self.layer.cornerRadius = U(15.5);
    return self;
}
- (void)setOnTrack:(BOOL)onTrack {
    _onTrack = onTrack;
    self.backgroundColor = onTrack ? VIaTheme.card : UIColor.clearColor;
    [self show];
}
- (void)setNames:(NSArray<NSString*>*)names {
    _names = [names copy];
    for (UIButton* b in _buttons) [b removeFromSuperview];
    [_buttons removeAllObjects];
    __weak VIaPills* weak = self;
    for (NSUInteger i = 0; i < names.count; ++i) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeCustom];
        b.accessibilityLabel = names[i];
        [b addAction:[UIAction actionWithHandler:^(UIAction*) { if (weak.tapped) weak.tapped(static_cast<NSInteger>(i)); }] forControlEvents:UIControlEventTouchUpInside];
        [b.heightAnchor constraintEqualToConstant:U(26)].active = YES;
        [b setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
        [_row addArrangedSubview:b];
        [_buttons addObject:b];
    }
    [self show];
}
- (void)setChosen:(NSInteger)chosen {
    _chosen = chosen;
    [self show];
}
- (void)setCount:(NSUInteger)n of:(NSUInteger)i {
    _counts[@(i)] = @(n);
    [self show];
}
- (void)show {
    [_buttons enumerateObjectsUsingBlock:^(UIButton* b, NSUInteger i, BOOL*) {
        const BOOL on = static_cast<NSInteger>(i) == self->_chosen;
        UIColor* color = !on ? [VIaTheme hex:0xA9A6B0 alpha:1] : self->_onTrack ? VIaTheme.textPrimary : VIaTheme.ink;
        NSMutableAttributedString* t = [[VIaTheme heading:self->_names[i] size:U(12.6) color:color] mutableCopy];
        if (const NSUInteger n = self->_counts[@(i)].unsignedIntegerValue)
            [t appendAttributedString:[VIaTheme heading:[NSString stringWithFormat:@"  %lu", (unsigned long)n] size:U(11) color:on ? color : VIaTheme.warn]];
        UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
        c.attributedTitle = t;
        c.titleLineBreakMode = NSLineBreakByClipping;
        c.contentInsets = NSDirectionalEdgeInsetsMake(0, U(13), 0, U(13));
        c.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
        c.background.backgroundColor = !on ? UIColor.clearColor : self->_onTrack ? VIaTheme.cardRaised : VIaTheme.textPrimary;
        b.configuration = c;
        b.selected = on;
    }];
}
@end

@implementation VIaRows
+ (UILabel*)label:(NSString*)text size:(CGFloat)size weight:(UIFontWeight)weight color:(UIColor*)color {
    UILabel* l = [UILabel new];
    l.text = text;
    l.numberOfLines = 0;
    l.font = [VIaTheme font:size weight:weight];
    l.textColor = color;
    return l;
}
+ (UILabel*)caption:(NSString*)text { return [self label:text size:U(11.2) weight:UIFontWeightRegular color:VIaTheme.textSecondary]; }

+ (void)makeCard:(UIView*)v {
    v.backgroundColor = VIaTheme.card;
    v.layer.cornerRadius = U(15);
    v.layer.cornerCurve = kCACornerCurveContinuous;
}

+ (UIView*)separator {
    UIView* v = [UIView new];
    v.backgroundColor = VIaTheme.stroke;
    [v.heightAnchor constraintEqualToConstant:1].active = YES;
    return v;
}

+ (UIView*)row:(NSString*)title detail:(NSString*)detail end:(UIView*)end {
    UILabel* t = [self label:title size:U(13.4) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    NSMutableArray<UIView*>* texts = [NSMutableArray arrayWithObject:t];
    if (detail.length) [texts addObject:[self label:detail size:U(11.2) weight:UIFontWeightRegular color:VIaTheme.textSecondary]];
    UIStackView* v = Stack(UILayoutConstraintAxisVertical, U(2), texts);
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(18), end ? @[ v, end ] : @[ v ]);
    h.layoutMarginsRelativeArrangement = YES;
    h.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(U(7), 0, U(7), 0);
    [h.heightAnchor constraintGreaterThanOrEqualToConstant:U(48)].active = YES;
    if (end) KeepWidth(end);
    return h;
}

+ (UIButton*)button:(NSString*)title tapped:(void (^)(UIView*))tapped {
    return [VIaButton buttonWithTitle:title symbol:nil style:VIaButtonStyleSecondary tapped:tapped];
}

+ (UIButton*)button:(NSString*)title values:(NSArray<NSString*>*)values selected:(NSInteger)selected changed:(void (^)(NSInteger))changed {
    VIaButton* b = [VIaButton buttonWithTitle:title symbol:nil style:VIaButtonStyleSecondary];
    UIButtonConfiguration* look = b.configuration;
    look.attributedTitle = [VIaTheme heading:title size:U(12.8) color:VIaTheme.accentB];
    look.image = [Symbol(@"chevron.up.chevron.down", U(8.5), UIImageSymbolWeightBold) imageWithTintColor:VIaTheme.textSecondary renderingMode:UIImageRenderingModeAlwaysOriginal];
    look.imageColorTransformer = nil;
    look.imagePlacement = NSDirectionalRectEdgeTrailing;
    look.background.backgroundColor = UIColor.clearColor;
    look.contentInsets = NSDirectionalEdgeInsetsMake(U(6), U(14), U(6), 0);
    b.configuration = look;
    __weak VIaButton* weak = b;
    __block NSInteger chosen = selected;
    // Made when it opens, so that the mark is at the present value.
    b.menu = [UIMenu menuWithTitle:@"" children:@[ [UIDeferredMenuElement elementWithUncachedProvider:^(void (^done)(NSArray<UIMenuElement*>*)) {
        NSMutableArray<UIMenuElement*>* all = [NSMutableArray new];
        [values enumerateObjectsUsingBlock:^(NSString* name, NSUInteger i, BOOL*) {
            UIAction* a = [UIAction actionWithTitle:name image:nil identifier:nil handler:^(UIAction*) {
                chosen = static_cast<NSInteger>(i);
                UIButtonConfiguration* c = weak.configuration;
                c.attributedTitle = [VIaTheme heading:name size:U(12.8) color:VIaTheme.accentB];
                weak.configuration = c;
                changed(chosen);
            }];
            a.state = static_cast<NSInteger>(i) == chosen ? UIMenuElementStateOn : UIMenuElementStateOff;
            [all addObject:a];
        }];
        done(all);
    }] ]];
    b.showsMenuAsPrimaryAction = YES;
    return b;
}

+ (UIButton*)link:(NSString*)title tapped:(void (^)(UIView*))tapped { return [self button:title tapped:tapped]; }

+ (UISegmentedControl*)choice:(NSArray<NSString*>*)names selected:(NSInteger)selected changed:(void (^)(NSInteger))changed {
    UISegmentedControl* s = [[UISegmentedControl alloc] initWithItems:names];
    s.selectedSegmentIndex = selected;
    s.selectedSegmentTintColor = VIaTheme.textPrimary;
    s.backgroundColor = VIaTheme.cardRaised;
    UIFont* font = [VIaTheme font:U(12) weight:UIFontWeightSemibold];
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : VIaTheme.textLight, NSFontAttributeName : font} forState:UIControlStateNormal];
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : VIaTheme.ink, NSFontAttributeName : font} forState:UIControlStateSelected];
    [s addAction:[UIAction actionWithHandler:^(UIAction* a) { changed(((UISegmentedControl*)a.sender).selectedSegmentIndex); }]
        forControlEvents:UIControlEventValueChanged];
    return s;
}

+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL))changed { return [self toggle:title detail:nil on:on changed:changed]; }
+ (UIView*)toggle:(NSString*)title detail:(NSString*)detail on:(BOOL)on changed:(void (^)(BOOL))changed {
    UISwitch* s = [UISwitch new];
    s.on = on;
    s.onTintColor = VIaTheme.accentA;
    s.accessibilityLabel = title;
    [s addAction:[UIAction actionWithHandler:^(UIAction* a) { changed(((UISwitch*)a.sender).on); }] forControlEvents:UIControlEventValueChanged];
    return [self row:title detail:detail end:s];
}

+ (UIView*)slider:(NSString*)title detail:(NSString*)detail from:(double)least to:(double)most value:(double)value
             text:(NSString* (^)(double))text changed:(void (^)(double))changed {
    UILabel* number = [self label:text(value) size:U(12.4) weight:UIFontWeightSemibold color:VIaTheme.textSecondary];
    number.textAlignment = NSTextAlignmentRight;
    [number.widthAnchor constraintEqualToConstant:U(42)].active = YES;
    UISlider* s = [UISlider new];
    s.minimumValue = static_cast<float>(least);
    s.maximumValue = static_cast<float>(most);
    s.value = static_cast<float>(value);
    s.minimumTrackTintColor = VIaTheme.accentA;
    s.maximumTrackTintColor = VIaTheme.cardRaised;
    s.thumbTintColor = UIColor.whiteColor;
    s.accessibilityLabel = title;
    NSLayoutConstraint* wide = [s.widthAnchor constraintEqualToConstant:U(150)];
    wide.priority = UILayoutPriorityDefaultHigh - 1;  // the title keeps its line, the slider gives way
    wide.active = YES;
    [s.widthAnchor constraintGreaterThanOrEqualToConstant:U(80)].active = YES;
    [s addAction:[UIAction actionWithHandler:^(UIAction* a) {
        const double now = ((UISlider*)a.sender).value;
        number.text = text(now);
        changed(now);
    }] forControlEvents:UIControlEventValueChanged];
    return [self row:title detail:detail end:Stack(UILayoutConstraintAxisHorizontal, U(8), @[ s, number ])];
}

+ (UIView*)status:(VIaStatus)state text:(NSString*)text detail:(NSString*)detail {
    UIImageView* icon = SymbolView([VIaTheme symbolForStatus:state], U(13), [VIaTheme colorForStatus:state]);
    icon.contentMode = UIViewContentModeCenter;
    [icon.widthAnchor constraintEqualToConstant:U(20)].active = YES;
    [icon.heightAnchor constraintEqualToConstant:U(18)].active = YES;
    NSMutableArray* col = [NSMutableArray arrayWithObject:[self label:text size:U(13.4) weight:UIFontWeightSemibold color:VIaTheme.textPrimary]];
    if (detail.length) [col addObject:[self caption:detail]];
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(9), @[ icon, Stack(UILayoutConstraintAxisVertical, U(2), col) ]);
    h.alignment = UIStackViewAlignmentTop;
    return h;
}
+ (UIView*)key:(NSString*)key value:(NSString*)value {
    UILabel* k = [self label:key size:U(12.4) weight:UIFontWeightRegular color:VIaTheme.textSecondary];
    KeepWidth(k);
    UILabel* v = [self label:value size:U(12.4) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    v.textAlignment = NSTextAlignmentRight;
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(12), @[ k, v ]);
    h.alignment = UIStackViewAlignmentFirstBaseline;
    return h;
}
@end
