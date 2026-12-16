#import "TouchControlsView.h"

#import "Settings.h"
#import "Theme.h"

namespace {
enum class Kind { Stick, Round, Pill };
}

@interface VIaPadElement : NSObject
@property(nonatomic, copy) NSString* name;
@property(nonatomic) Kind kind;
@property(nonatomic) CGPoint home;   // default centre, normalised
@property(nonatomic) CGFloat size;   // diameter (stick, round) or width (pill)
@property(nonatomic, copy) NSString* label;
@property(nonatomic, strong) UIColor* tint;
@property(nonatomic) uint32_t mask;  // button bit
@property(nonatomic, strong) UIView* view;
@property(nonatomic, strong) UIView* thumb;  // sticks
@property(nonatomic, weak) UITouch* touch;
@property(nonatomic) CGPoint grabOffset;
@property(nonatomic) CGPoint center;  // normalised, current
@end
@implementation VIaPadElement
@end

@implementation VIaTouchControlsView {
    NSArray<VIaPadElement*>* _elements;
    VIaPadState _state;
    UIImpactFeedbackGenerator* _haptic;
    UILabel* _hint;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.multipleTouchEnabled = YES;
        self.backgroundColor = UIColor.clearColor;
        [self buildElements];
        _hint = [UILabel new];
        _hint.text = @"Drag a control to move it";
        _hint.font = [VIaTheme font:13 weight:UIFontWeightSemibold];
        _hint.textColor = VIaTheme.textSecondary;
        _hint.textAlignment = NSTextAlignmentCenter;
        _hint.hidden = YES;
        [self addSubview:_hint];
        [self reloadFromSettings];
    }
    return self;
}

static VIaPadElement* Make(NSString* name, Kind k, CGFloat x, CGFloat y, CGFloat size, NSString* label, UIColor* tint,
                           uint32_t mask) {
    VIaPadElement* e = [VIaPadElement new];
    e.name = name;
    e.kind = k;
    e.home = CGPointMake(x, y);
    e.center = e.home;
    e.size = size;
    e.label = label;
    e.tint = tint;
    e.mask = mask;
    return e;
}

- (void)buildElements {
    UIColor* white = [UIColor colorWithWhite:1 alpha:1];
    NSArray<VIaPadElement*>* list = @[
        Make(@"lstick", Kind::Stick, 0.13, 0.68, 118, @"L", white, VIaPadL3),
        Make(@"rstick", Kind::Stick, 0.64, 0.78, 92, @"R", white, VIaPadR3),
        Make(@"A", Kind::Round, 0.87, 0.80, 54, @"A", [VIaTheme hex:0x3DDC97 alpha:1], VIaPadA),
        Make(@"B", Kind::Round, 0.94, 0.60, 54, @"B", [VIaTheme hex:0xFF5C6C alpha:1], VIaPadB),
        Make(@"X", Kind::Round, 0.80, 0.60, 54, @"X", [VIaTheme hex:0x4DA3FF alpha:1], VIaPadX),
        Make(@"Y", Kind::Round, 0.87, 0.40, 54, @"Y", [VIaTheme hex:0xFFB020 alpha:1], VIaPadY),
        Make(@"LB", Kind::Pill, 0.10, 0.10, 74, @"LB", white, VIaPadLB),
        Make(@"LT", Kind::Pill, 0.23, 0.10, 74, @"LT", white, 0),
        Make(@"RT", Kind::Pill, 0.77, 0.10, 74, @"RT", white, 0),
        Make(@"RB", Kind::Pill, 0.90, 0.10, 74, @"RB", white, VIaPadRB),
        Make(@"Back", Kind::Pill, 0.42, 0.09, 58, @"VIEW", white, VIaPadBack),
        Make(@"Start", Kind::Pill, 0.58, 0.09, 58, @"MENU", white, VIaPadStart),
    ];
    for (VIaPadElement* e in list) {
        UIView* v = [UIView new];
        v.userInteractionEnabled = NO;
        v.layer.borderWidth = 2;
        v.layer.borderColor = [e.tint colorWithAlphaComponent:0.7].CGColor;
        v.backgroundColor = [e.tint colorWithAlphaComponent:0.14];
        UILabel* l = [UILabel new];
        l.text = e.label;
        l.textAlignment = NSTextAlignmentCenter;
        l.textColor = [e.tint colorWithAlphaComponent:0.95];
        l.font = [VIaTheme font:(e.kind == Kind::Round ? 20 : 12) weight:UIFontWeightHeavy];
        l.tag = 77;
        l.userInteractionEnabled = NO;
        if (e.kind == Kind::Stick) {
            UIView* t = [UIView new];
            t.backgroundColor = [UIColor colorWithWhite:1 alpha:0.32];
            t.layer.borderWidth = 2;
            t.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.7].CGColor;
            t.userInteractionEnabled = NO;
            [v addSubview:t];
            e.thumb = t;
        } else {
            [v addSubview:l];
        }
        e.view = v;
        [self addSubview:v];
    }
    _elements = list;
}

- (VIaPadState)state { return _state; }

- (void)reloadFromSettings {
    VIaSettings* s = VIaSettings.shared;
    for (VIaPadElement* e in _elements) {
        NSValue* v = [s padPositionFor:e.name];
        e.center = v ? v.CGPointValue : e.home;
        e.view.alpha = s.controlOpacity;
    }
    [self setNeedsLayout];
}

- (void)resetLayout {
    [VIaSettings.shared resetPadLayout];
    [self reloadFromSettings];
}

- (void)setEditing:(BOOL)editing {
    _editing = editing;
    _hint.hidden = !editing;
    for (VIaPadElement* e in _elements) {
        e.view.layer.borderColor = (editing ? VIaTheme.accentB : [e.tint colorWithAlphaComponent:0.7]).CGColor;
        e.view.layer.borderWidth = editing ? 2.5 : 2;
    }
    [self releaseAll];
}

- (CGSize)sizeOf:(VIaPadElement*)e {
    const CGFloat k = VIaSettings.shared.controlScale;
    // Keep the layout usable in a small preview: never larger than 38% of the shorter side.
    const CGFloat cap = MIN(self.bounds.size.width, self.bounds.size.height) * 0.38;
    CGFloat d = e.size * k;
    if (e.kind != Kind::Pill) d = MIN(d, cap * (e.kind == Kind::Stick ? 1.0 : 0.62));
    else d = MIN(d, self.bounds.size.width * 0.14);
    return e.kind == Kind::Pill ? CGSizeMake(d, MAX(24, d * 0.45)) : CGSizeMake(d, d);
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGSize b = self.bounds.size;
    for (VIaPadElement* e in _elements) {
        const CGSize sz = [self sizeOf:e];
        CGPoint c = CGPointMake(e.center.x * b.width, e.center.y * b.height);
        c.x = MAX(sz.width / 2, MIN(b.width - sz.width / 2, c.x));
        c.y = MAX(sz.height / 2, MIN(b.height - sz.height / 2, c.y));
        e.view.bounds = CGRectMake(0, 0, sz.width, sz.height);
        e.view.center = c;
        e.view.layer.cornerRadius = e.kind == Kind::Pill ? sz.height / 2 : sz.width / 2;
        [e.view viewWithTag:77].frame = e.view.bounds;
        if (e.thumb) {
            const CGFloat td = sz.width * 0.46;
            e.thumb.bounds = CGRectMake(0, 0, td, td);
            e.thumb.layer.cornerRadius = td / 2;
            if (!e.touch) e.thumb.center = CGPointMake(sz.width / 2, sz.height / 2);
        }
    }
    _hint.frame = CGRectMake(0, b.height * 0.42, b.width, 22);
}

#pragma mark - touches

- (VIaPadElement*)elementAt:(CGPoint)p {
    for (VIaPadElement* e in [_elements reverseObjectEnumerator]) {
        if (e.touch) continue;
        const CGRect f = CGRectInset(e.view.frame, -10, -10);
        if (e.kind == Kind::Pill ? CGRectContainsPoint(f, p)
                                 : hypot(p.x - e.view.center.x, p.y - e.view.center.y) <= f.size.width / 2)
            return e;
    }
    return nil;
}

- (void)haptic {
    if (!VIaSettings.shared.haptics) return;
    if (!_haptic) _haptic = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    [_haptic impactOccurred];
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (UITouch* t in touches) {
        const CGPoint p = [t locationInView:self];
        VIaPadElement* e = [self elementAt:p];
        if (!e) continue;
        e.touch = t;
        if (_editing) {
            e.grabOffset = CGPointMake(e.view.center.x - p.x, e.view.center.y - p.y);
            [UIView animateWithDuration:0.12 animations:^{ e.view.transform = CGAffineTransformMakeScale(1.1, 1.1); }];
            continue;
        }
        [self haptic];
        [self apply:e at:p];
    }
    [self publish];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (VIaPadElement* e in _elements) {
        if (!e.touch || ![touches containsObject:e.touch]) continue;
        const CGPoint p = [e.touch locationInView:self];
        if (_editing) {
            const CGSize b = self.bounds.size;
            e.center = CGPointMake(MAX(0.04, MIN(0.96, (p.x + e.grabOffset.x) / b.width)),
                                   MAX(0.06, MIN(0.94, (p.y + e.grabOffset.y) / b.height)));
            [self setNeedsLayout];
        } else {
            [self apply:e at:p];
        }
    }
    [self publish];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self finish:touches]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self finish:touches]; }

- (void)finish:(NSSet<UITouch*>*)touches {
    for (VIaPadElement* e in _elements) {
        if (!e.touch || ![touches containsObject:e.touch]) continue;
        e.touch = nil;
        if (_editing) {
            [VIaSettings.shared setPadPosition:e.center for:e.name];
            [UIView animateWithDuration:0.12 animations:^{ e.view.transform = CGAffineTransformIdentity; }];
        } else {
            [self release:e];
        }
    }
    [self publish];
}

- (void)releaseAll {
    for (VIaPadElement* e in _elements) {
        e.touch = nil;
        e.view.transform = CGAffineTransformIdentity;
        [self release:e];
    }
    [self publish];
}

// Presses a button or moves a stick for a touch at p.
- (void)apply:(VIaPadElement*)e at:(CGPoint)p {
    if (e.kind == Kind::Stick) {
        const CGSize sz = e.view.bounds.size;
        const CGFloat R = sz.width / 2 * 0.82;
        CGPoint c = [self convertPoint:e.view.center toView:self];
        CGFloat dx = p.x - c.x, dy = p.y - c.y;
        const CGFloat len = hypot(dx, dy);
        if (len > R) { dx *= R / len; dy *= R / len; }
        e.thumb.center = CGPointMake(sz.width / 2 + dx, sz.height / 2 + dy);
        const float x = float(dx / R), y = float(-dy / R);
        if ([e.name isEqualToString:@"lstick"]) { _state.lx = x; _state.ly = y; }
        else { _state.rx = x; _state.ry = y; }
        return;
    }
    e.view.backgroundColor = [e.tint colorWithAlphaComponent:0.45];
    if ([e.name isEqualToString:@"LT"]) _state.lt = 1;
    else if ([e.name isEqualToString:@"RT"]) _state.rt = 1;
    else _state.buttons |= e.mask;
}

- (void)release:(VIaPadElement*)e {
    if (e.kind == Kind::Stick) {
        e.thumb.center = CGPointMake(e.view.bounds.size.width / 2, e.view.bounds.size.height / 2);
        if ([e.name isEqualToString:@"lstick"]) { _state.lx = 0; _state.ly = 0; }
        else { _state.rx = 0; _state.ry = 0; }
        return;
    }
    e.view.backgroundColor = [e.tint colorWithAlphaComponent:0.14];
    if ([e.name isEqualToString:@"LT"]) _state.lt = 0;
    else if ([e.name isEqualToString:@"RT"]) _state.rt = 0;
    else _state.buttons &= ~e.mask;
}

- (void)publish {
    if (self.onChange) self.onChange(_state);
}
@end
