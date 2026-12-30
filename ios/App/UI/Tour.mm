#import "Tour.h"

#if TARGET_OS_SIMULATOR

#import "DeviceFacts.h"
#import "Game.h"
#import "GameMenu.h"
#import "GameViewController.h"
#import "LogBuffer.h"
#import "PadEditorViewController.h"
#import "PageViewController.h"
#import "Settings.h"
#import "Shaders.h"

using via::app::std_of;

@interface VIaTourFinger : UIViewController
@property(nonatomic, readonly) UIView* dot;
@end
@implementation VIaTourFinger
- (void)viewDidLoad {
    [super viewDidLoad];
    _dot = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 44, 44)];
    _dot.backgroundColor = [UIColor colorWithWhite:1 alpha:0.42];
    _dot.layer.cornerRadius = 22;
    _dot.layer.borderWidth = 1.5;
    _dot.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.8].CGColor;
    _dot.alpha = 0;
    [self.view addSubview:_dot];
}
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end

@implementation VIaTour {
    VIaRootViewController* _root;
    double _slow;
    UIWindow* _over;
    VIaTourFinger* _finger;
    NSArray<NSString*>* _steps;
    NSUInteger _at;
    CFTimeInterval _began, _length;
    void (^_moving)(double part);
    dispatch_block_t _then;
}

static VIaTour* gTour;

+ (void)run:(NSString*)path slow:(double)slow over:(VIaRootViewController*)root {
    gTour = [VIaTour new];
    gTour->_root = root;
    gTour->_slow = MAX(slow, 1);
    gTour->_steps = [[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] componentsSeparatedByString:@"\n"];
    [gTour begin];
}

- (void)begin {
    _over = [[UIWindow alloc] initWithWindowScene:_root.view.window.windowScene];
    _over.windowLevel = UIWindowLevelAlert + 100;
    _over.userInteractionEnabled = NO;
    _over.rootViewController = _finger = [VIaTourFinger new];
    _over.hidden = NO;
    _finger.dot.center = CGPointMake(_over.bounds.size.width * 0.5, _over.bounds.size.height * 0.75);
    [[CADisplayLink displayLinkWithTarget:self selector:@selector(tick)] addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    [self next];
}

#pragma mark - time

- (void)tick {
    for (UIWindow* w in _root.view.window.windowScene.windows)
        if (w != _over && w.layer.speed != static_cast<float>(1 / _slow)) w.layer.speed = static_cast<float>(1 / _slow);
    if (!_then) return;
    const double part = _length > 0 ? MIN((CACurrentMediaTime() - _began) / _length, 1) : 1;
    if (_moving) _moving(part * part * part * (part * (part * 6 - 15) + 10));
    if (part < 1) return;
    dispatch_block_t then = _then;
    _then = nil;
    _moving = nil;
    then();
}

- (void)take:(double)seconds moving:(void (^)(double))moving then:(dispatch_block_t)then {
    _began = CACurrentMediaTime();
    _length = seconds * _slow;
    _moving = [moving copy];
    _then = [then copy];
}

#pragma mark - what is on the screen

- (UIViewController*)top {
    UIViewController* v = _root;
    while (v.presentedViewController && !v.presentedViewController.isBeingDismissed) v = v.presentedViewController;
    return v;
}

static BOOL Shown(UIView* v) { return !v.hidden && v.alpha > 0.01; }

static NSString* NameOf(UIView* v) {
    if ([v isKindOfClass:UILabel.class]) return ((UILabel*)v).text;
    if (![v isKindOfClass:UIControl.class]) return nil;
    if ([v isKindOfClass:UIButton.class])
        if (NSString* title = ((UIButton*)v).configuration.attributedTitle.string ?: ((UIButton*)v).configuration.title; title.length) return title;
    return v.accessibilityLabel;
}

static void Collect(UIView* v, NSString* name, NSMutableArray<UIView*>* out) {
    if (!Shown(v)) return;
    if ([NameOf(v) isEqualToString:name] || ([v isKindOfClass:UIControl.class] && [v.accessibilityLabel isEqualToString:name])) [out addObject:v];
    for (UIView* one in v.subviews) Collect(one, name, out);
}

static UIControl* ControlIn(UIView* v) {
    if (!Shown(v)) return nil;
    if ([v isKindOfClass:UISwitch.class] || [v isKindOfClass:UISlider.class] || [v isKindOfClass:UIButton.class]) return (UIControl*)v;
    for (UIView* one in v.subviews)
        if (UIControl* c = ControlIn(one)) return c;
    return nil;
}

- (UIView*)named:(NSString*)name last:(BOOL)last {
    NSMutableArray<UIView*>* all = [NSMutableArray new];
    Collect([self top].view, name, all);
    if (!all.count)
        for (UIWindow* w in _root.view.window.windowScene.windows)
            if (w != _over) Collect(w, name, all);
    if (!all.count) [VIaLog warn:@"Tour: nothing is called %@", name];
    return last ? all.lastObject : all.firstObject;
}

// The control itself, or the one at the end of the row with that title.
- (UIControl*)control:(NSString*)name last:(BOOL)last {
    UIView* v = [self named:name last:last];
    for (int i = 0; v && i < 4; ++i, v = v.superview) {
        if ([v isKindOfClass:UIControl.class]) return (UIControl*)v;
        if (UIControl* c = ControlIn(v)) return c;
    }
    return nil;
}

static UIScrollView* ScrollOf(UIView* v) {
    while (v && ![v isKindOfClass:UIScrollView.class]) v = v.superview;
    return (UIScrollView*)v;
}

- (UIScrollView*)page {
    UIViewController* top = [self top];
    if (top == _root) top = _root.childViewControllers.lastObject;
    if ([top isKindOfClass:VIaPageViewController.class]) return ((VIaPageViewController*)top).scroll;
    NSMutableArray<UIView*>* todo = [NSMutableArray arrayWithObject:top.view];
    for (NSUInteger i = 0; i < todo.count; ++i) {
        if ([todo[i] isKindOfClass:UIScrollView.class]) return (UIScrollView*)todo[i];
        [todo addObjectsFromArray:todo[i].subviews];
    }
    return nil;
}

#pragma mark - the finger

- (void)scroll:(UIScrollView*)sv to:(CGFloat)y then:(dispatch_block_t)then {
    [sv layoutIfNeeded];
    const CGFloat least = -sv.adjustedContentInset.top, most = MAX(least, sv.contentSize.height - sv.bounds.size.height + sv.adjustedContentInset.bottom);
    const CGFloat from = sv.contentOffset.y, to = MIN(MAX(y, least), most);
    if (!sv || fabs(to - from) < 1) return then();
    UIView* dot = _finger.dot;
    const CGPoint middle = [sv convertPoint:CGPointMake(CGRectGetMidX(sv.bounds), CGRectGetMidY(sv.bounds)) toView:nil];
    const CGFloat drag = MIN(MAX(from - to, -90), 90);
    [self move:CGPointMake(middle.x, middle.y - drag / 2) then:^{
        [self take:0.45 + 0.0011 * fabs(to - from) moving:^(double part) {
            sv.contentOffset = CGPointMake(sv.contentOffset.x, from + (to - from) * part);
            const double hand = MIN(part * 2, 1);  // it lets go half way
            dot.center = CGPointMake(middle.x, middle.y - drag / 2 + drag * hand);
            dot.alpha = part < 0.5 ? 1 : MAX(0, 1 - (part - 0.5) * 4);
        } then:then];
    }];
}

- (void)move:(CGPoint)to then:(dispatch_block_t)then {
    UIView* dot = _finger.dot;
    const CGPoint from = dot.center;
    const CGFloat shown = dot.alpha;
    [self take:0.28 + 0.0005 * hypot(to.x - from.x, to.y - from.y) moving:^(double part) {
        dot.center = CGPointMake(from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part);
        dot.alpha = shown + (1 - shown) * part;
    } then:then];
}

- (void)press:(UIView*)v at:(CGFloat)across then:(dispatch_block_t)then {
    if (!v) return [self next];
    UIScrollView* sv = ScrollOf(v.superview);
    const CGRect in = sv ? [v convertRect:v.bounds toView:sv] : CGRectZero;
    if (sv && sv.contentSize.height > sv.bounds.size.height && !CGRectContainsRect(CGRectInset(sv.bounds, -4, 6), in))
        return [self scroll:sv to:CGRectGetMidY(in) - sv.bounds.size.height * 0.55 then:^{ [self touch:v at:across then:then]; }];
    [self touch:v at:across then:then];
}

- (void)touch:(UIView*)v at:(CGFloat)across then:(dispatch_block_t)then {
    UIView* dot = _finger.dot;
    UIControl* c = [v isKindOfClass:UIControl.class] ? (UIControl*)v : nil;
    [self move:[v convertPoint:CGPointMake(v.bounds.size.width * across, CGRectGetMidY(v.bounds)) toView:nil] then:^{
        c.highlighted = YES;
        [self take:0.13 moving:^(double part) { dot.transform = CGAffineTransformMakeScale(1 - 0.22 * part, 1 - 0.22 * part); } then:^{
            c.highlighted = NO;
            then();
            if (self->_then) return void(dot.transform = CGAffineTransformIdentity);  // `then` goes on by itself
            [self take:0.35 moving:^(double part) {
                dot.transform = CGAffineTransformMakeScale(0.78 + 0.22 * part, 0.78 + 0.22 * part);
                dot.alpha = 1 - 0.65 * part;
            } then:^{ [self next]; }];
        }];
    }];
}

#pragma mark - the script

- (void)next {
    if (_at >= _steps.count) return [self end];
    NSString* step = [_steps[_at++] stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
    if (!step.length || [step hasPrefix:@"#"]) return [self next];
    const NSRange space = [step rangeOfString:@" "];
    NSString* verb = space.length ? [step substringToIndex:space.location] : step;
    NSString* rest = space.length ? [step substringFromIndex:NSMaxRange(space)] : @"";
    NSArray<NSString*>* two = [rest componentsSeparatedByString:@"="];
    [VIaLog add:@"Tour: %@", step];
    if ([verb isEqualToString:@"wait"]) return [self take:rest.doubleValue moving:nil then:^{ [self next]; }];
    if ([verb isEqualToString:@"tap"] || [verb isEqualToString:@"tab"]) {
        UIControl* c = [self control:rest last:[verb isEqualToString:@"tab"]];
        return [self press:c at:0.5 then:^{ [c sendActionsForControlEvents:UIControlEventTouchUpInside]; }];
    }
    if ([verb isEqualToString:@"flip"]) {
        UISwitch* s = (UISwitch*)[self control:rest last:NO];
        return [self press:s at:0.5 then:^{
            if (![s isKindOfClass:UISwitch.class]) return;
            [s setOn:!s.on animated:YES];
            [self take:0.3 moving:nil then:^{  // a page that is made anew has another switch in its place
                [s sendActionsForControlEvents:UIControlEventValueChanged];
                [self next];
            }];
        }];
    }
    if ([verb isEqualToString:@"touch"]) return [self press:[self named:rest last:NO] at:0.5 then:^{}];
    if ([verb isEqualToString:@"pick"]) return [self pick:two.firstObject label:two.lastObject];
    if ([verb isEqualToString:@"slide"]) {
        UISlider* s = (UISlider*)[self control:two.firstObject last:NO];
        if (![s isKindOfClass:UISlider.class]) return [self next];
        const float from = s.value, to = s.minimumValue + (s.maximumValue - s.minimumValue) * two.lastObject.floatValue;
        const auto across = [s](float v) { return 0.04 + 0.92 * (v - s.minimumValue) / (s.maximumValue - s.minimumValue); };
        UIView* dot = _finger.dot;
        return [self press:s at:across(from) then:^{
            [self take:1.1 moving:^(double part) {
                s.value = from + (to - from) * static_cast<float>(part);
                dot.center = CGPointMake([s convertPoint:CGPointMake(s.bounds.size.width * across(s.value), 0) toView:nil].x, dot.center.y);
                [s sendActionsForControlEvents:UIControlEventValueChanged];
            } then:^{ [self next]; }];
        }];
    }
    if ([verb isEqualToString:@"scroll"]) {
        UIScrollView* sv = [self page];
        return [self scroll:sv to:sv.contentOffset.y + rest.doubleValue then:^{ [self next]; }];
    }
    if ([verb isEqualToString:@"back"]) {
        [[self top].presentingViewController dismissViewControllerAnimated:YES completion:nil];
        return [self take:0.6 moving:nil then:^{ [self next]; }];
    }
    if ([verb isEqualToString:@"import"]) {
        [VIaGame.shared importArchiveAtPath:rest from:_root.childViewControllers.lastObject];
        return [self waitFor:^BOOL { return VIaGame.shared.name != nil; } atMost:60];
    }
    if ([verb isEqualToString:@"shaders"])
        return [self waitFor:^BOOL { const auto s = [VIaShaders.shared state]; return s.all > 0 && s.made + s.refused >= s.all; } atMost:90];
    if ([verb isEqualToString:@"choose"]) {
        VIaPadEditorViewController* e = (VIaPadEditorViewController*)[self top];
        if ([e isKindOfClass:VIaPadEditorViewController.class]) [e choose:rest size:0];
        return [self take:0.4 moving:nil then:^{ [self next]; }];
    }
    if ([verb isEqualToString:@"game"]) {
        VIaGameViewController* screen = [VIaGameViewController new];
        screen.modalPresentationStyle = UIModalPresentationFullScreen;
        [_root presentViewController:screen animated:YES completion:nil];
        return [self take:0.9 moving:nil then:^{ [self next]; }];
    }
    if ([verb isEqualToString:@"menu"]) {
        VIaGameViewController* screen = (VIaGameViewController*)[self top];
        if ([screen isKindOfClass:VIaGameViewController.class]) [screen openMenu];
        return [self take:0.7 moving:nil then:^{ [self next]; }];
    }
    [VIaLog warn:@"Tour: no step is called %@", verb];
    [self next];
}

// The list opens as it does under a finger; what is chosen in it is then set, for only a real finger can choose.
- (void)pick:(NSString*)title label:(NSString*)label {
    UIButton* b = (UIButton*)[self control:title last:NO];
    if (![b isKindOfClass:UIButton.class]) return [self next];
    std::string key, value;
    for (const auto& o : via::app::options())
        for (const auto& v : o.values)
            if (o.title == std_of(title) && v.label == std_of(label)) key = o.key, value = v.value;
    [self press:b at:0.6 then:^{
        [b performPrimaryAction];
        [self take:0.75 moving:nil then:^{
            NSMutableArray<UIView*>* all = [NSMutableArray new];
            for (UIWindow* w in self->_root.view.window.windowScene.windows)
                if (w != self->_over) Collect(w, label, all);
            UIView* dot = self->_finger.dot;
            const dispatch_block_t set = ^{
                [b.contextMenuInteraction dismissMenu];
                [self take:0.4 moving:^(double part) { dot.alpha = 1 - 0.65 * part; } then:^{
                    if (!key.empty()) [VIaSettings.shared set:value of:key];
                    [self take:0.2 moving:nil then:^{ [self next]; }];
                }];
            };
            if (UIView* v = all.lastObject) [self move:[v convertPoint:CGPointMake(CGRectGetMidX(v.bounds), CGRectGetMidY(v.bounds)) toView:nil] then:set];
            else set();
        }];
    }];
}

- (void)waitFor:(BOOL (^)(void))ready atMost:(double)seconds {
    if (ready() || seconds <= 0) return [self next];
    [self take:0.25 moving:nil then:^{ [self waitFor:ready atMost:seconds - 0.25]; }];
}

- (void)end {
    [VIaLog add:@"Tour: done"];
    NSString* documents = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    [@"done\n" writeToFile:[documents stringByAppendingPathComponent:@"tour-done.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

@end

#endif
