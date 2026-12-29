#import "TouchControlsView.h"

#import "DeviceFacts.h"
#import "Settings.h"
#import "Theme.h"

using via::app::ns_of;
using via::app::PadButton;
using via::app::PadInput;
using via::app::PadPlace;

// The two that SF Symbols lacks.
static UIImage* Drawn(CGFloat size, void (^path)(UIBezierPath* p), CGFloat line) {
    UIGraphicsImageRenderer* r = [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(size, size)];
    return [r imageWithActions:^(UIGraphicsImageRendererContext* c) {
        CGContextScaleCTM(c.CGContext, size / 24, size / 24);
        UIBezierPath* p = [UIBezierPath bezierPath];
        path(p);
        [UIColor.whiteColor set];
        if (line > 0) {
            p.lineWidth = line;
            p.lineCapStyle = kCGLineCapRound;
            [p stroke];
        } else {
            [p fill];
        }
    }];
}

UIImage* VIaPadSymbol(const std::string& symbol, CGFloat size) {
    if (symbol == "own.pistol")
        return Drawn(size * 1.35, ^(UIBezierPath* p) {
            const CGPoint out[] = {{2, 6}, {21, 6}, {21, 10.5}, {12.8, 10.5}, {12.2, 13.6}, {9.8, 14}, {8.2, 20}, {3.4, 20}, {5.6, 10.5}, {2, 10.5}};
            [p moveToPoint:out[0]];
            for (const CGPoint& c : out) [p addLineToPoint:c];
            [p closePath];
        }, 0);
    if (symbol == "own.wheel")
        return Drawn(size * 1.3, ^(UIBezierPath* p) {
            [p appendPath:[UIBezierPath bezierPathWithOvalInRect:CGRectMake(3, 3, 18, 18)]];
            [p appendPath:[UIBezierPath bezierPathWithOvalInRect:CGRectMake(9, 9, 6, 6)]];
            for (int i = 0; i < 6; ++i) {
                const CGFloat a = M_PI / 3 * i;
                [p moveToPoint:CGPointMake(12 + 3 * cos(a), 12 + 3 * sin(a))];
                [p addLineToPoint:CGPointMake(12 + 9 * cos(a), 12 + 9 * sin(a))];
            }
        }, 1.6);
    UIImage* i = [UIImage systemImageNamed:ns_of(symbol) withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:size weight:UIImageSymbolWeightMedium]];
    return [i imageWithTintColor:UIColor.whiteColor renderingMode:UIImageRenderingModeAlwaysOriginal];
}

@interface VIaPadElement : NSObject {
@public
    PadButton button;
    PadPlace place;
}
@property(nonatomic, strong) UIView* view;
@property(nonatomic, strong) UIView* thumb;  // of a stick
@property(nonatomic, strong) UIImageView* icon;
@property(nonatomic, strong) UILabel* label;
@property(nonatomic, weak) UITouch* touch;
@property(nonatomic) BOOL latched;  // aiming goes on without a finger
@property(nonatomic) CGPoint grab;
@end
@implementation VIaPadElement
@end

@implementation VIaTouchControlsView {
    NSArray<VIaPadElement*>* _elements;
    via::app::TouchState _state;
    BOOL _upperRowOnly;
    UIImpactFeedbackGenerator* _haptic;
    __weak UITouch* _look;  // the finger that turns the camera
    CGPoint _lookAt, _lookFrom;
    CADisplayLink* _link;
}

- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    self.multipleTouchEnabled = YES;
    self.clipsToBounds = YES;
    [self build];
    return self;
}

- (void)build {
    for (VIaPadElement* e in _elements) [e.view removeFromSuperview];
    NSMutableArray<VIaPadElement*>* all = [NSMutableArray new];
    for (const PadButton& b : via::app::pad_buttons(_driving)) {
        VIaPadElement* e = [VIaPadElement new];
        e->button = b;
        UIView* v = [UIView new];
        v.userInteractionEnabled = NO;
        v.layer.borderWidth = 1;
        if (b.input == PadInput::LeftStick) {
            UIView* t = [UIView new];
            t.backgroundColor = [UIColor colorWithWhite:1 alpha:0.28];
            t.layer.borderWidth = 1;
            t.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.6].CGColor;
            [v addSubview:t];
            e.thumb = t;
        } else {
            e.icon = [UIImageView new];
            e.icon.contentMode = UIViewContentModeCenter;
            e.label = [UILabel new];
            e.label.textAlignment = NSTextAlignmentCenter;
            e.label.adjustsFontSizeToFitWidth = YES;
            [v addSubview:e.icon];
            [v addSubview:e.label];
        }
        e.view = v;
        [self addSubview:v];
        [all addObject:e];
    }
    _elements = all;
    [self reloadFromSettings];
}

- (via::app::TouchState)state { return _state; }

- (void)reloadFromSettings {
    VIaSettings* s = VIaSettings.shared;
    for (VIaPadElement* e in _elements) {
        e->place = [s placeOf:e->button];
        const BOOL own = e->button.stays && !_editing;  // the way to the settings stays, whatever was hidden
        e.view.hidden = e->button.input == PadInput::AppMenu && own ? NO : (e->place.hidden && !_editing) || (_upperRowOnly && !e->button.stays);
        e.view.alpha = !_editing ? s.controlOpacity : e->place.hidden ? 0.3 : 1;
    }
    [self showChosen];
    [self setNeedsLayout];
}

- (void)setDriving:(BOOL)driving {
    if (driving == _driving) return;
    [self releaseAll];
    _driving = driving;
    [self build];
}

- (void)setEditing:(BOOL)editing {
    _editing = editing;
    [self releaseAll];
    [self reloadFromSettings];
}

- (void)setChosen:(NSString*)chosen {
    _chosen = [chosen copy];
    [self showChosen];
}

- (void)showChosen {
    for (VIaPadElement* e in _elements) {
        const BOOL on = _editing && [ns_of(e->button.id) isEqualToString:_chosen];
        e.view.layer.borderColor = (on ? VIaTheme.accentA : [UIColor colorWithWhite:1 alpha:0.35]).CGColor;
        e.view.layer.borderWidth = on ? 3 : 1;
        [self shade:e];
    }
}

- (void)shade:(VIaPadElement*)e {
    const BOOL down = !_editing && (e.touch || e.latched) && !e.thumb;
    e.view.backgroundColor = down ? [VIaTheme.accentA colorWithAlphaComponent:0.75] : [UIColor colorWithRed:0.05 green:0.05 blue:0.08 alpha:0.5];
}

- (void)layoutSubviews {
    [super layoutSubviews];
    const CGSize b = self.bounds.size;
    const CGFloat k = b.height / 440 * VIaSettings.shared.controlScale;
    for (VIaPadElement* e in _elements) {
        const CGFloat d = round(e->button.size * e->place.scale * k);
        CGPoint c = CGPointMake(e->place.x * b.width, e->place.y * b.height);
        c.x = MAX(d / 2, MIN(b.width - d / 2, c.x));
        c.y = MAX(d / 2, MIN(b.height - d / 2, c.y));
        e.view.bounds = CGRectMake(0, 0, d, d);
        e.view.center = c;
        if (e.thumb) {
            e.view.layer.cornerRadius = d / 2;
            e.thumb.bounds = CGRectMake(0, 0, d * 0.44, d * 0.44);
            e.thumb.layer.cornerRadius = d * 0.22;
            if (!e.touch) e.thumb.center = CGPointMake(d / 2, d / 2);
        } else if (e.icon.frame.size.width != d) {
            e.icon.frame = e.label.frame = CGRectInset(e.view.bounds, 3, 3);
            e.icon.image = VIaPadSymbol(e->button.symbol, d * 0.4);
            e.label.attributedText = e.icon.image ? nil : [VIaTheme heading:ns_of(e->button.name) size:d * 0.26 color:UIColor.whiteColor];
        }
    }
}

#pragma mark - touches

- (VIaPadElement*)elementAt:(CGPoint)p {
    VIaPadElement* best = nil;
    CGFloat least = 0;
    for (VIaPadElement* e in _elements) {
        if (e.view.hidden || e.touch || !CGRectContainsPoint(CGRectInset(e.view.frame, -7, -7), p)) continue;
        const CGFloat far = hypot(p.x - e.view.center.x, p.y - e.view.center.y);
        if (!best || far < least) best = e, least = far;
    }
    return best;
}

- (void)tick {  // under the finger as it goes down
    if (!VIaSettings.shared.haptics) return;
    if (!_haptic) _haptic = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    [_haptic impactOccurred];
}

- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    for (UITouch* t in touches) {
        const CGPoint p = [t locationInView:self];
        VIaPadElement* e = [self elementAt:p];
        if (_editing) {
            NSString* name = e ? ns_of(e->button.id) : nil;
            self.chosen = name;
            if (_chose) _chose(name);
            if (!e) continue;
            e.touch = t;
            e.grab = CGPointMake(e.view.center.x - p.x, e.view.center.y - p.y);
            continue;
        }
        if (!e || e->button.camera) [self look:t from:p];
        if (!e) continue;
        e.touch = t;
        [self tick];
        if (e->place.input == PadInput::NextLayout) {
            [self nextLayout];
            return;
        }
        if (e->place.input == PadInput::AppMenu) {
            e.touch = nil;
            if (_openMenu) _openMenu();
            continue;
        }
        if (e->button.id == "aim" && VIaSettings.shared.aimStays) e.latched = !e.latched;
        [self shade:e];
        if (e.thumb) [self moveStick:e to:p];
    }
    [self publish];
}

- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_look && [touches containsObject:_look]) _lookAt = [_look locationInView:self];
    for (VIaPadElement* e in _elements) {
        if (!e.touch || ![touches containsObject:e.touch]) continue;
        const CGPoint p = [e.touch locationInView:self];
        if (_editing) {
            if (_dragging) _dragging(YES);
            e->place.x = (p.x + e.grab.x) / self.bounds.size.width;
            e->place.y = (p.y + e.grab.y) / self.bounds.size.height;
            e->place = via::app::in_range(e->place);
            [self setNeedsLayout];
        } else if (e.thumb) {
            [self moveStick:e to:p];
        }
    }
    [self publish];
}

- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self finish:touches]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self finish:touches]; }

- (void)finish:(NSSet<UITouch*>*)touches {
    if (_look && [touches containsObject:_look]) [self stopLooking];
    for (VIaPadElement* e in _elements) {
        if (!e.touch || ![touches containsObject:e.touch]) continue;
        e.touch = nil;
        if (_editing) {
            [VIaSettings.shared setPlace:e->place of:e->button];
            if (_dragging) _dragging(NO);
        }
        [self shade:e];
        [self setNeedsLayout];
    }
    [self publish];
}

- (void)releaseAll {
    [self stopLooking];
    for (VIaPadElement* e in _elements) {
        e.touch = nil;
        e.latched = NO;
        [self shade:e];
    }
    _state = {};
    [self setNeedsLayout];
    [self publish];
}

// Walking, driving, the upper row alone, walking.
- (void)nextLayout {
    [self releaseAll];
    if (_upperRowOnly) {
        _upperRowOnly = NO;
        [self reloadFromSettings];
    } else if (_driving) {
        _upperRowOnly = YES;
        self.driving = NO;
    } else {
        self.driving = YES;
    }
}

- (void)moveStick:(VIaPadElement*)e to:(CGPoint)p {
    const CGFloat d = e.view.bounds.size.width, reach = d * 0.4;
    CGFloat dx = p.x - e.view.center.x, dy = p.y - e.view.center.y;
    const CGFloat far = hypot(dx, dy);
    if (far > reach) dx *= reach / far, dy *= reach / far;
    e.thumb.center = CGPointMake(d / 2 + dx, d / 2 + dy);
    _state.lx = static_cast<float>(dx / reach);
    _state.ly = static_cast<float>(-dy / reach);
}

#pragma mark - the camera

// The right stick leans as far as the finger is ahead of a point that follows it: a drag turns the camera, and a finger that rests stops it.
- (void)look:(UITouch*)t from:(CGPoint)p {
    if (_look) return;
    _look = t;
    _lookAt = _lookFrom = p;
    if (_link) return;
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(turn:)];
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

- (void)turn:(CADisplayLink*)link {
    if (!_look) return [self stopLooking];
    const CGFloat reach = 26 / VIaSettings.shared.cameraSpeed;  // points for the whole way
    CGFloat dx = (_lookAt.x - _lookFrom.x) / reach, dy = (_lookAt.y - _lookFrom.y) / reach;
    const CGFloat follow = 1 - exp(-(link.targetTimestamp - link.timestamp) * 14);
    _lookFrom.x += (_lookAt.x - _lookFrom.x) * follow;
    _lookFrom.y += (_lookAt.y - _lookFrom.y) * follow;
    const CGFloat far = hypot(dx, dy);
    if (far > 1) dx /= far, dy /= far;
    _state.rx = static_cast<float>(dx);
    _state.ry = static_cast<float>(-dy);
    [self publish];
}

- (void)stopLooking {
    _look = nil;
    [_link invalidate];
    _link = nil;
    _state.rx = _state.ry = 0;
}

- (void)didMoveToWindow {
    [super didMoveToWindow];
    if (!self.window) [self releaseAll];  // the display link holds this view
}

- (void)publish {
    if (_editing) return;
    _state.buttons = 0;
    _state.lt = _state.rt = 0;
    BOOL moving = NO;
    for (VIaPadElement* e in _elements) {
        if (e.thumb) moving |= e.touch != nil;
        const BOOL latch = e->button.id == "aim" && VIaSettings.shared.aimStays;
        if (latch ? !e.latched : !e.touch) continue;
        _state.buttons |= via::app::input_bits(e->place.input);
        if (e->place.input == PadInput::LT) _state.lt = 1;
        if (e->place.input == PadInput::RT) _state.rt = 1;
    }
    if (!moving) _state.lx = _state.ly = 0;
    if (_onChange) _onChange(_state);
}
@end
