#import "Components.h"

@implementation VIaCardView {
    UIStackView* _stack;
    NSString* _title;
}
- (NSString*)title { return _title; }
- (instancetype)initWithTitle:(NSString*)title symbol:(NSString*)symbol {
    if ((self = [super initWithFrame:CGRectZero])) {
        _title = [title copy];
        self.backgroundColor = VIaTheme.card;
        self.layer.cornerRadius = 22;
        self.layer.cornerCurve = kCACornerCurveContinuous;
        self.layer.borderWidth = 1;
        self.layer.borderColor = VIaTheme.stroke.CGColor;

        _stack = [UIStackView new];
        _stack.axis = UILayoutConstraintAxisVertical;
        _stack.spacing = 12;
        _stack.translatesAutoresizingMaskIntoConstraints = NO;
        [self addSubview:_stack];
        [NSLayoutConstraint activateConstraints:@[
            [_stack.topAnchor constraintEqualToAnchor:self.topAnchor constant:16],
            [_stack.bottomAnchor constraintEqualToAnchor:self.bottomAnchor constant:-16],
            [_stack.leadingAnchor constraintEqualToAnchor:self.leadingAnchor constant:16],
            [_stack.trailingAnchor constraintEqualToAnchor:self.trailingAnchor constant:-16],
        ]];
        if (title.length) {
            UILabel* l = [UILabel new];
            l.attributedText = [[NSAttributedString alloc] initWithString:title.uppercaseString attributes:@{
                NSFontAttributeName : [VIaTheme font:12 weight:UIFontWeightBold],
                NSForegroundColorAttributeName : VIaTheme.textSecondary,
                NSKernAttributeName : @1.2,
            }];
            UIView* header = l;
            if (symbol) {
                UIImageView* icon = [[UIImageView alloc]
                    initWithImage:[UIImage systemImageNamed:symbol
                                          withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:13
                                                                                                           weight:UIImageSymbolWeightBold]]];
                icon.tintColor = VIaTheme.accentB;
                icon.contentMode = UIViewContentModeScaleAspectFit;
                [icon setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
                UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ icon, l ]];
                h.spacing = 8;
                h.alignment = UIStackViewAlignmentCenter;
                header = h;
            }
            [_stack addArrangedSubview:header];
        }
    }
    return self;
}
- (UIStackView*)stack { return _stack; }
@end

@implementation VIaChipView
+ (instancetype)chip:(NSString*)text symbol:(NSString*)symbol status:(VIaStatus)status {
    VIaChipView* c = [VIaChipView new];
    UIColor* tint = [VIaTheme colorForStatus:status];
    c.backgroundColor = [tint colorWithAlphaComponent:0.16];
    c.layer.cornerRadius = 15;
    c.layer.cornerCurve = kCACornerCurveContinuous;
    UILabel* l = [UILabel new];
    l.text = text;
    l.font = [VIaTheme font:13 weight:UIFontWeightSemibold];
    l.textColor = tint;
    NSMutableArray* items = [NSMutableArray new];
    if (symbol) {
        UIImageView* i = [[UIImageView alloc]
            initWithImage:[UIImage systemImageNamed:symbol
                                  withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:12
                                                                                                   weight:UIImageSymbolWeightBold]]];
        i.tintColor = tint;
        [items addObject:i];
    }
    [items addObject:l];
    UIStackView* s = [[UIStackView alloc] initWithArrangedSubviews:items];
    s.spacing = 6;
    s.alignment = UIStackViewAlignmentCenter;
    s.translatesAutoresizingMaskIntoConstraints = NO;
    [c addSubview:s];
    [NSLayoutConstraint activateConstraints:@[
        [s.leadingAnchor constraintEqualToAnchor:c.leadingAnchor constant:11],
        [s.trailingAnchor constraintEqualToAnchor:c.trailingAnchor constant:-12],
        [s.topAnchor constraintEqualToAnchor:c.topAnchor constant:6],
        [s.bottomAnchor constraintEqualToAnchor:c.bottomAnchor constant:-6],
    ]];
    return c;
}
@end

@implementation VIaGradientButton {
    CAGradientLayer* _gradient;
    VIaButtonStyle _style;
}
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style {
    VIaGradientButton* b = [VIaGradientButton buttonWithType:UIButtonTypeCustom];
    b->_style = style;
    const BOOL play = style == VIaButtonStylePlay;
    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.title = title;
    c.contentInsets = play ? NSDirectionalEdgeInsetsMake(20, 18, 20, 18) : NSDirectionalEdgeInsetsMake(14, 18, 14, 18);
    c.imagePadding = play ? 12 : 8;
    if (symbol)
        c.image = [UIImage systemImageNamed:symbol
                          withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:play ? 22 : 16
                                                                                           weight:UIImageSymbolWeightBold]];
    UIColor* fg = style == VIaButtonStyleDestructive ? VIaTheme.bad : UIColor.whiteColor;
    c.baseForegroundColor = fg;
    // The colour in every state: iOS paints a disabled title almost black, and the button dims itself (setEnabled:).
    c.imageColorTransformer = ^UIColor*(UIColor*) { return fg; };
    c.titleTextAttributesTransformer = ^NSDictionary*(NSDictionary* in) {
        NSMutableDictionary* d = [in mutableCopy];
        d[NSFontAttributeName] = play ? [VIaTheme font:24 weight:UIFontWeightHeavy] : [VIaTheme font:17 weight:UIFontWeightBold];
        d[NSForegroundColorAttributeName] = fg;
        return d;
    };
    b.configuration = c;
    b.layer.cornerRadius = play ? 22 : 16;
    b.layer.cornerCurve = kCACornerCurveContinuous;
    b.clipsToBounds = YES;
    if (play || style == VIaButtonStylePrimary) {
        b->_gradient = [CAGradientLayer layer];
        b->_gradient.colors = @[ (id)VIaTheme.accentA.CGColor, (id)VIaTheme.accentB.CGColor ];
        b->_gradient.startPoint = CGPointMake(0, 0.2);
        b->_gradient.endPoint = CGPointMake(1, 0.8);
        [b.layer insertSublayer:b->_gradient atIndex:0];
    } else {
        b.backgroundColor = VIaTheme.cardRaised;
        b.layer.borderWidth = 1;
        b.layer.borderColor = VIaTheme.stroke.CGColor;
    }
    return b;
}
+ (instancetype)buttonWithTitle:(NSString*)title symbol:(NSString*)symbol style:(VIaButtonStyle)style tapped:(void (^)(UIView*))tapped {
    VIaGradientButton* b = [self buttonWithTitle:title symbol:symbol style:style];
    [b addAction:[UIAction actionWithHandler:^(UIAction* a) { tapped(a.sender); }] forControlEvents:UIControlEventTouchUpInside];
    return b;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    _gradient.frame = self.bounds;
}
- (void)setEnabled:(BOOL)enabled {
    [super setEnabled:enabled];
    self.alpha = enabled ? 1.0 : 0.5;
}
- (void)setHighlighted:(BOOL)highlighted {
    [super setHighlighted:highlighted];
    self.transform = highlighted ? CGAffineTransformMakeScale(0.97, 0.97) : CGAffineTransformIdentity;
}
@end

@implementation VIaRows
+ (UILabel*)caption:(NSString*)text {
    UILabel* l = [UILabel new];
    l.text = text;
    l.numberOfLines = 0;
    l.font = [VIaTheme font:13 weight:UIFontWeightRegular];
    l.textColor = VIaTheme.textSecondary;
    return l;
}
+ (UIView*)separator {
    UIView* v = [UIView new];
    v.backgroundColor = VIaTheme.stroke;
    [v.heightAnchor constraintEqualToConstant:1].active = YES;
    return v;
}
+ (UIButton*)link:(NSString*)title tapped:(void (^)(UIView*))tapped {
    UIButtonConfiguration* c = [UIButtonConfiguration plainButtonConfiguration];
    c.title = title;
    c.baseForegroundColor = VIaTheme.accentB;
    c.contentInsets = NSDirectionalEdgeInsetsMake(8, 8, 8, 0);
    c.titleTextAttributesTransformer = ^NSDictionary*(NSDictionary* in) {
        NSMutableDictionary* d = [in mutableCopy];
        d[NSFontAttributeName] = [VIaTheme font:15 weight:UIFontWeightSemibold];
        return d;
    };
    UIButton* b = [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithTitle:title image:nil identifier:nil handler:^(UIAction* a) { tapped(a.sender); }]];
    [b setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [b setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    return b;
}
+ (UISegmentedControl*)choice:(NSArray<NSString*>*)names selected:(NSInteger)selected changed:(void (^)(NSInteger))changed {
    UISegmentedControl* s = [[UISegmentedControl alloc] initWithItems:names];
    s.selectedSegmentIndex = selected;
    s.selectedSegmentTintColor = VIaTheme.accentA;
    [s setTitleTextAttributes:@{NSForegroundColorAttributeName : UIColor.whiteColor, NSFontAttributeName : [VIaTheme font:14 weight:UIFontWeightSemibold]}
                     forState:UIControlStateNormal];
    [s addAction:[UIAction actionWithHandler:^(UIAction* a) { changed(((UISegmentedControl*)a.sender).selectedSegmentIndex); }]
        forControlEvents:UIControlEventValueChanged];
    return s;
}
+ (UIView*)toggle:(NSString*)title on:(BOOL)on changed:(void (^)(BOOL))changed {
    UILabel* l = [UILabel new];
    l.text = title;
    l.numberOfLines = 0;
    l.font = [VIaTheme font:16 weight:UIFontWeightSemibold];
    l.textColor = VIaTheme.textPrimary;
    UISwitch* w = [UISwitch new];
    w.on = on;
    w.onTintColor = VIaTheme.accentA;
    w.accessibilityLabel = title;
    [w addAction:[UIAction actionWithHandler:^(UIAction* a) { changed(((UISwitch*)a.sender).on); }] forControlEvents:UIControlEventValueChanged];
    [w setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* row = [[UIStackView alloc] initWithArrangedSubviews:@[ l, w ]];
    row.spacing = 12;
    row.alignment = UIStackViewAlignmentCenter;
    return row;
}
+ (UIView*)status:(VIaStatus)state text:(NSString*)text detail:(NSString*)detail {
    UIImageView* icon = [[UIImageView alloc]
        initWithImage:[UIImage systemImageNamed:[VIaTheme symbolForStatus:state]
                              withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:17
                                                                                               weight:UIImageSymbolWeightSemibold]]];
    icon.tintColor = [VIaTheme colorForStatus:state];
    icon.contentMode = UIViewContentModeTop;
    [icon.widthAnchor constraintEqualToConstant:22].active = YES;
    [icon setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UILabel* t = [UILabel new];
    t.text = text;
    t.numberOfLines = 0;
    t.font = [VIaTheme font:15 weight:UIFontWeightSemibold];
    t.textColor = VIaTheme.textPrimary;
    NSMutableArray* col = [NSMutableArray arrayWithObject:t];
    if (detail.length) [col addObject:[self caption:detail]];
    UIStackView* v = [[UIStackView alloc] initWithArrangedSubviews:col];
    v.axis = UILayoutConstraintAxisVertical;
    v.spacing = 2;
    UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ icon, v ]];
    h.spacing = 10;
    h.alignment = UIStackViewAlignmentTop;
    return h;
}
+ (UIView*)key:(NSString*)key value:(NSString*)value {
    UILabel* k = [UILabel new];
    k.text = key;
    k.font = [VIaTheme font:14 weight:UIFontWeightRegular];
    k.textColor = VIaTheme.textSecondary;
    [k setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [k setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UILabel* v = [UILabel new];
    v.text = value;
    v.numberOfLines = 0;
    v.textAlignment = NSTextAlignmentRight;
    v.font = [VIaTheme mono:13];
    v.textColor = VIaTheme.textPrimary;
    UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ k, v ]];
    h.spacing = 12;
    h.alignment = UIStackViewAlignmentFirstBaseline;
    return h;
}
@end
