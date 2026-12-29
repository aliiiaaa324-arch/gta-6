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

static void KeepWidth(UIView* v) {
    [v setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [v setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
}

@implementation VIaCardView {
    UIStackView* _stack;
    NSString* _title;
}
- (NSString*)title { return _title; }
- (instancetype)initWithTitle:(NSString*)title symbol:(NSString*)symbol {
    if ((self = [super initWithFrame:CGRectZero])) {
        _title = [title copy];
        _stack = Stack(UILayoutConstraintAxisVertical, U(9), @[]);
        _stack.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_stack];
        [NSLayoutConstraint activateConstraints:@[
            [_stack.topAnchor constraintEqualToAnchor:self.topAnchor],
            [_stack.bottomAnchor constraintEqualToAnchor:self.bottomAnchor],
            [_stack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor],
            [_stack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor],
        ]];
        if (title.length) {
            UILabel* l = [UILabel new];
            l.attributedText = [VIaTheme heading:title size:U(15) color:VIaTheme.accentA];
            l.accessibilityTraits = UIAccessibilityTraitHeader;
            [_stack addArrangedSubview:symbol ? Stack(UILayoutConstraintAxisHorizontal, U(7), @[ SymbolView(symbol, U(12), VIaTheme.accentA), l ]) : l];
        }
        [_stack addArrangedSubview:[VIaRows separator]];
    }
    return self;
}
- (UIStackView*)stack { return _stack; }
@end

@implementation VIaChipView
+ (instancetype)chip:(NSString*)text symbol:(NSString*)symbol status:(VIaStatus)status {
    VIaChipView* c = [VIaChipView new];
    UILabel* l = [VIaRows label:text size:U(13.3) weight:UIFontWeightRegular color:VIaTheme.textLight];
    l.numberOfLines = 1;
    UIStackView* s = Stack(UILayoutConstraintAxisHorizontal, U(6), symbol ? @[ SymbolView(symbol, U(11.5), [VIaTheme colorForStatus:status]), l ] : @[ l ]);
    s.translatesAutoresizingMaskIntoConstraints = NO;
    [c addSubview:s];
    [NSLayoutConstraint activateConstraints:@[
        [s.leadingAnchor constraintEqualToAnchor:c.leadingAnchor], [s.trailingAnchor constraintEqualToAnchor:c.trailingAnchor],
        [s.topAnchor constraintEqualToAnchor:c.topAnchor], [s.bottomAnchor constraintEqualToAnchor:c.bottomAnchor],
    ]];
    KeepWidth(c);
    return c;
}
@end

@implementation VIaButton {
    CAShapeLayer* _shape;
    VIaButtonStyle _style;
}
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style {
    VIaButton* b = [VIaButton buttonWithType:UIButtonTypeCustom];
    b->_style = style;
    const BOOL cream = style == VIaButtonStylePlay || style == VIaButtonStylePrimary;
    UIColor* fg = cream ? VIaTheme.ink : style == VIaButtonStyleDestructive ? VIaTheme.bad : style == VIaButtonStyleChosen ? VIaTheme.accentA : VIaTheme.textPrimary;
    const CGFloat size = U(style == VIaButtonStylePlay ? 18 : cream ? 16.7 : 15.5);
    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.attributedTitle = [VIaTheme heading:title size:size color:fg];
    c.titleLineBreakMode = NSLineBreakByTruncatingTail;
    c.contentInsets = NSDirectionalEdgeInsetsMake(U(8), U(cream ? 20 : 12), U(8), U(cream ? 26 : 12));
    c.imagePadding = U(cream ? 11 : 8);
    if (symbol) c.image = Symbol(symbol, size * 0.8, UIImageSymbolWeightBold);
    c.baseForegroundColor = fg;
    c.imageColorTransformer = ^UIColor*(UIColor*) { return fg; };  // in every state: the button dims itself (setEnabled:)
    c.background.backgroundColor = UIColor.clearColor;
    c.background.cornerRadius = 0;
    if (style == VIaButtonStyleSecondary || style == VIaButtonStyleDestructive) {
        c.background.strokeColor = style == VIaButtonStyleDestructive ? [VIaTheme.bad colorWithAlphaComponent:0.6] : VIaTheme.border;
        c.background.strokeWidth = MAX(1, U(1));
    }
    b.configuration = c;
    if (cream) {
        b->_shape = [CAShapeLayer layer];
        b->_shape.fillColor = VIaTheme.textPrimary.CGColor;
        [b.layer insertSublayer:b->_shape atIndex:0];
    }
    [b.heightAnchor constraintGreaterThanOrEqualToConstant:U(style == VIaButtonStylePlay ? 42 : 38)].active = YES;
    b.accessibilityLabel = title;
    return b;
}
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView*))tapped {
    VIaButton* b = [self buttonWithTitle:title symbol:symbol style:style];
    [b addAction:[UIAction actionWithHandler:^(UIAction* a) { tapped(a.sender); }] forControlEvents:UIControlEventTouchUpInside];
    return b;
}
// The configuration measures the title without the space between its letters.
- (CGSize)intrinsicContentSize {
    CGSize s = [super intrinsicContentSize];
    UIButtonConfiguration* c = self.configuration;
    if (!c.image) s.width = MAX(s.width, ceil(c.attributedTitle.size.width) + c.contentInsets.leading + c.contentInsets.trailing + 2);
    return s;
}
- (void)setWaiting:(BOOL)waiting {
    _waiting = waiting;
    UIButtonConfiguration* c = self.configuration;
    c.showsActivityIndicator = waiting;
    self.configuration = c;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_shape) return;
    const CGFloat w = self.bounds.size.width, h = self.bounds.size.height, slant = U(7);
    UIBezierPath* p = [UIBezierPath bezierPath];
    [p moveToPoint:CGPointZero];
    [p addLineToPoint:CGPointMake(w, 0)];
    [p addLineToPoint:CGPointMake(w - slant, h)];
    [p addLineToPoint:CGPointMake(0, h)];
    [p closePath];
    _shape.path = p.CGPath;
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

@implementation VIaColorView {
    CAGradientLayer* _colors_layer;
    CAShapeLayer* _bands[3];
    CAGradientLayer *_dark, *_foot;
    CAShapeLayer* _outline;
}
- (instancetype)initWithColors:(VIaColors)colors {
    if (!(self = [super initWithFrame:CGRectZero])) return nil;
    self.userInteractionEnabled = NO;
    _colors_layer = [CAGradientLayer layer];
    _colors_layer.startPoint = CGPointMake(0.1, 0);
    _colors_layer.endPoint = CGPointMake(0.95, 1);
    [self.layer addSublayer:_colors_layer];
    for (int i = 0; i < 3; ++i) {
        _bands[i] = [CAShapeLayer layer];
        _bands[i].fillColor = (i == 1 ? [UIColor colorWithWhite:0 alpha:0.14] : [UIColor colorWithWhite:1 alpha:i ? 0.12 : 0.08]).CGColor;
        [self.layer addSublayer:_bands[i]];
    }
    _dark = [CAGradientLayer layer];
    _foot = [CAGradientLayer layer];
    [self.layer addSublayer:_dark];
    [self.layer addSublayer:_foot];
    _outline = [CAShapeLayer layer];
    self.layer.mask = _outline;
    self.colors = colors;
    return self;
}
- (void)setColors:(VIaColors)colors {
    _colors = colors;
    static const uint32_t kStops[][3] = {
        {0x5A1E9E, 0xF0246E, 0xFF9A3D},  // sunset
        {0x3A1BD0, 0xC01FD6, 0xFF3D8E},  // neon
        {0x0B3FA8, 0x0A9BD1, 0x21E0B5},  // lagoon
        {0x2E17A8, 0x6A35F2, 0xB06BFF},  // violet
        {0x8E1140, 0xF23A3A, 0xFFA63D},  // ember
        {0x0A5A5A, 0x12A86B, 0xD9D94A},  // palm
    };
    NSMutableArray* all = [NSMutableArray new];
    for (uint32_t c : kStops[colors]) [all addObject:(id)[VIaTheme hex:c alpha:1].CGColor];
    _colors_layer.colors = all;
}
- (void)setShade:(CGFloat)shade {
    _shade = shade;
    [self setNeedsLayout];
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat w = self.bounds.size.width, h = self.bounds.size.height;
    if (w <= 0 || h <= 0) return;
    [CATransaction begin];
    CATransaction.disableActions = YES;
    for (CALayer* l in @[ _colors_layer, _dark, _foot ]) l.frame = self.bounds;
    const CGFloat lean = (_slantLeft ?: _slantRight) / h;  // of the slanted side, to the left for each point down
    const CGFloat starts[3] = {0.18, 0.46, 0.74}, widths[3] = {0.13, 0.07, 0.17};
    for (int i = 0; i < 3; ++i) {
        const CGFloat x = w * starts[i] + lean * h, d = w * widths[i];
        UIBezierPath* p = [UIBezierPath bezierPath];
        [p moveToPoint:CGPointMake(x, 0)];
        [p addLineToPoint:CGPointMake(x + d, 0)];
        [p addLineToPoint:CGPointMake(x + d - lean * h, h)];
        [p addLineToPoint:CGPointMake(x - lean * h, h)];
        [p closePath];
        _bands[i].path = p.CGPath;
    }
    UIColor* black = VIaTheme.background;
    _dark.startPoint = CGPointMake(0, 0.5);
    _dark.endPoint = CGPointMake(1, 0.5);
    _dark.colors = @[ (id)[black colorWithAlphaComponent:MIN(1, _shade * (_shadeFromLeft ? 1.35 : 1))].CGColor, (id)[black colorWithAlphaComponent:_shade * (_shadeFromLeft ? 0.35 : 1)].CGColor ];
    _foot.startPoint = CGPointMake(0.5, 0.35);
    _foot.endPoint = CGPointMake(0.5, 1);
    _foot.colors = @[ (id)[black colorWithAlphaComponent:0].CGColor, (id)[black colorWithAlphaComponent:_shade > 0 ? 0.55 : 0].CGColor ];
    UIBezierPath* edge = [UIBezierPath bezierPath];
    [edge moveToPoint:CGPointMake(_slantLeft, 0)];
    [edge addLineToPoint:CGPointMake(w, 0)];
    [edge addLineToPoint:CGPointMake(w - _slantRight, h)];
    [edge addLineToPoint:CGPointMake(0, h)];
    [edge closePath];
    _outline.path = edge.CGPath;
    [CATransaction commit];
}
@end

@implementation VIaNameRow {
    NSMutableArray<UIButton*>* _buttons;
    NSMutableDictionary<NSNumber*, NSNumber*>* _counts;
    UIView* _line;
}
- (void)setNames:(NSArray<NSString*>*)names {
    _names = [names copy];
    for (UIButton* b in _buttons) [b removeFromSuperview];
    _buttons = [NSMutableArray new];
    __weak VIaNameRow* weak = self;
    [names enumerateObjectsUsingBlock:^(NSString* name, NSUInteger i, BOOL*) {
        UIButton* b = [UIButton buttonWithType:UIButtonTypeCustom];
        b.accessibilityLabel = name;
        [b addAction:[UIAction actionWithHandler:^(UIAction*) { weak.tapped(static_cast<NSInteger>(i)); }] forControlEvents:UIControlEventTouchUpInside];
        [self addSubview:b];
        [self->_buttons addObject:b];
    }];
    if (!_line) {
        _line = [UIView new];
        _line.backgroundColor = VIaTheme.accentA;
        [self addSubview:_line];
    }
    [self show];
}
- (void)setChosen:(NSInteger)chosen {
    _chosen = chosen;
    [self show];
}
- (void)setCount:(NSUInteger)n of:(NSInteger)i {
    if (!_counts) _counts = [NSMutableDictionary new];
    _counts[@(i)] = @(n);
    [self show];
}
- (void)show {
    [_buttons enumerateObjectsUsingBlock:^(UIButton* b, NSUInteger i, BOOL*) {
        const BOOL on = static_cast<NSInteger>(i) == self->_chosen;
        NSMutableAttributedString* t = [[VIaTheme heading:self->_names[i] size:self->_size color:on ? VIaTheme.textPrimary : VIaTheme.textLight] mutableCopy];
        if (const NSUInteger n = self->_counts[@(i)].unsignedIntegerValue) {
            NSMutableAttributedString* count = [[VIaTheme heading:[NSString stringWithFormat:@" %lu", (unsigned long)n] size:self->_size * 0.7 color:VIaTheme.accentA] mutableCopy];
            [count addAttribute:NSBaselineOffsetAttributeName value:@(self->_size * 0.35) range:NSMakeRange(0, count.length)];
            [t appendAttributedString:count];
        }
        [b setAttributedTitle:t forState:UIControlStateNormal];
        b.selected = on;
    }];
    [self setNeedsLayout];
}
- (CGFloat)widthOf:(UIButton*)b { return ceil([b attributedTitleForState:UIControlStateNormal].size.width); }
- (CGFloat)width {
    CGFloat w = 0;
    for (UIButton* b in _buttons) w += [self widthOf:b] + (w > 0 ? _gap : 0);
    return w;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    const CGFloat h = self.bounds.size.height;
    CGFloat x = 0;
    _line.hidden = _chosen < 0 || _chosen >= static_cast<NSInteger>(_buttons.count);
    for (NSUInteger i = 0; i < _buttons.count; ++i) {
        const CGFloat w = [self widthOf:_buttons[i]];
        _buttons[i].frame = CGRectMake(x - _gap / 2, 0, w + _gap, h);  // no dead space between two
        if (static_cast<NSInteger>(i) == _chosen) _line.frame = CGRectMake(x, h / 2 + U(14.3), w, U(3));
        x += w + _gap;
    }
}
- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent*)e { return CGRectContainsPoint(CGRectInset(self.bounds, -_gap / 2, 0), p); }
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
+ (UILabel*)caption:(NSString*)text { return [self label:text size:U(12.5) weight:UIFontWeightRegular color:VIaTheme.textSecondary]; }

+ (UIView*)separator {
    UIView* v = [UIView new];
    v.backgroundColor = VIaTheme.stroke;
    [v.heightAnchor constraintEqualToConstant:1].active = YES;
    return v;
}

// All rows end in one column, as wide as this, or in a wider one for what needs it.
static const CGFloat kEndWidth = 100;

+ (UIView*)row:(NSString*)title detail:(NSString*)detail end:(UIView*)end {
    UILabel* t = [self label:title size:U(15.7) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    NSMutableArray<UIView*>* texts = [NSMutableArray arrayWithObject:t];
    if (detail.length) [texts addObject:[self label:detail size:U(13) weight:UIFontWeightRegular color:VIaTheme.textSecondary]];
    UIStackView* v = Stack(UILayoutConstraintAxisVertical, U(3), texts);
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(18), end ? @[ v, end ] : @[ v ]);
    h.layoutMarginsRelativeArrangement = YES;
    h.directionalLayoutMargins = NSDirectionalEdgeInsetsMake(U(7), 0, U(7), 0);
    [h.heightAnchor constraintGreaterThanOrEqualToConstant:U(54.6)].active = YES;
    if (end) {
        [end.widthAnchor constraintGreaterThanOrEqualToConstant:U(kEndWidth)].active = YES;
        [end setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
        [end setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    }
    return h;
}

+ (UIButton*)button:(NSString*)title tapped:(void (^)(UIView*))tapped {
    return [VIaButton buttonWithTitle:title symbol:nil style:VIaButtonStyleSecondary tapped:tapped];
}

+ (UIButton*)button:(NSString*)title values:(NSArray<NSString*>*)values selected:(NSInteger)selected changed:(void (^)(NSInteger))changed {
    VIaButton* b = [VIaButton buttonWithTitle:title symbol:nil style:VIaButtonStyleSecondary];
    __weak VIaButton* weak = b;
    __block NSInteger chosen = selected;
    // Made when it opens, so that the mark is at the present value.
    b.menu = [UIMenu menuWithTitle:@"" children:@[ [UIDeferredMenuElement elementWithUncachedProvider:^(void (^done)(NSArray<UIMenuElement*>*)) {
        NSMutableArray<UIMenuElement*>* all = [NSMutableArray new];
        [values enumerateObjectsUsingBlock:^(NSString* name, NSUInteger i, BOOL*) {
            UIAction* a = [UIAction actionWithTitle:name image:nil identifier:nil handler:^(UIAction*) {
                chosen = static_cast<NSInteger>(i);
                UIButtonConfiguration* c = weak.configuration;
                c.attributedTitle = [VIaTheme heading:name size:U(15.5) color:VIaTheme.textPrimary];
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
    s.selectedSegmentTintColor = VIaTheme.accentA;
    UIFont* font = [VIaTheme font:U(12.5) weight:UIFontWeightSemibold];
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : VIaTheme.textLight, NSFontAttributeName : font} forState:UIControlStateNormal];
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : VIaTheme.ink, NSFontAttributeName : font} forState:UIControlStateSelected];
    [s addAction:[UIAction actionWithHandler:^(UIAction* a) { changed(((UISegmentedControl*)a.sender).selectedSegmentIndex); }]
        forControlEvents:UIControlEventValueChanged];
    return s;
}

static void ShowSwitch(VIaButton* b, BOOL on) {
    UIButtonConfiguration* c = b.configuration;
    c.attributedTitle = [VIaTheme heading:on ? @"On" : @"Off" size:U(15.5) color:on ? VIaTheme.accentA : VIaTheme.textSecondary];
    c.background.strokeColor = on ? VIaTheme.accentA : VIaTheme.border;
    b.configuration = c;
    b.selected = on;
    b.accessibilityValue = on ? @"On" : @"Off";
}

+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL))changed { return [self toggle:title detail:nil on:on changed:changed]; }
+ (UIView*)toggle:(NSString*)title detail:(NSString*)detail on:(BOOL)on changed:(void (^)(BOOL))changed {
    VIaButton* b = [VIaButton buttonWithTitle:@"Off" symbol:nil style:VIaButtonStyleSecondary tapped:^(UIView* sender) {
        const BOOL now = !((UIButton*)sender).selected;
        ShowSwitch((VIaButton*)sender, now);
        changed(now);
    }];
    ShowSwitch(b, on);
    b.accessibilityLabel = title;
    return [self row:title detail:detail end:b];
}

+ (UIView*)slider:(NSString*)title detail:(NSString*)detail from:(double)least to:(double)most value:(double)value
             text:(NSString* (^)(double))text changed:(void (^)(double))changed {
    UILabel* number = [self label:text(value) size:U(13) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    number.textAlignment = NSTextAlignmentRight;
    [number.widthAnchor constraintEqualToConstant:U(42)].active = YES;
    UISlider* s = [UISlider new];
    s.minimumValue = static_cast<float>(least);
    s.maximumValue = static_cast<float>(most);
    s.value = static_cast<float>(value);
    s.minimumTrackTintColor = VIaTheme.accentA;
    s.maximumTrackTintColor = VIaTheme.cardRaised;
    s.thumbTintColor = VIaTheme.textPrimary;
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
    [icon.heightAnchor constraintEqualToConstant:U(19)].active = YES;
    NSMutableArray* col = [NSMutableArray arrayWithObject:[self label:text size:U(14.5) weight:UIFontWeightSemibold color:VIaTheme.textPrimary]];
    if (detail.length) [col addObject:[self caption:detail]];
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(9), @[ icon, Stack(UILayoutConstraintAxisVertical, U(2), col) ]);
    h.alignment = UIStackViewAlignmentTop;
    return h;
}
+ (UIView*)key:(NSString*)key value:(NSString*)value {
    UILabel* k = [self label:key size:U(13) weight:UIFontWeightRegular color:VIaTheme.textSecondary];
    KeepWidth(k);
    UILabel* v = [self label:value size:U(13) weight:UIFontWeightSemibold color:VIaTheme.textPrimary];
    v.textAlignment = NSTextAlignmentRight;
    UIStackView* h = Stack(UILayoutConstraintAxisHorizontal, U(12), @[ k, v ]);
    h.alignment = UIStackViewAlignmentFirstBaseline;
    return h;
}
@end
