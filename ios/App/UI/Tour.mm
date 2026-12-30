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
#import "Setup.h"
#import "Shaders.h"

using via::app::std_of;

@implementation VIaTour {
    VIaRootViewController* _root;
    double _slow;
    NSArray<NSString*>* _steps;
    NSUInteger _at;
    CFTimeInterval _start, _began, _length;
    NSMutableString* _marks;
    void (^_moving)(double part);
    dispatch_block_t _then;
}

static VIaTour* gTour;
static NSString* gJit;

+ (void)run:(NSString*)path slow:(double)slow over:(VIaRootViewController*)root {
    gTour = [VIaTour new];
    gTour->_root = root;
    gTour->_slow = MAX(slow, 1);
    gTour->_steps = [[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] componentsSeparatedByString:@"\n"];
    [gTour begin];
}

+ (void)showJitIn:(via::app::JitFacts&)f {
    if (!gJit) return;
    f.engine_linked = true;
    f.simulator = false;
    f.txm = via::app::Txm::Present;
    f.arena = [gJit isEqualToString:@"ready"] ? via::app::ArenaState::Ready : [gJit isEqualToString:@"working"] ? via::app::ArenaState::WaitingForDebugger : via::app::ArenaState::Idle;
}

- (void)begin {
    _start = CACurrentMediaTime();
    _marks = [NSMutableString new];
    [[CADisplayLink displayLinkWithTarget:self selector:@selector(tick)] addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
    [self next];
}

#pragma mark - time

- (void)tick {
    for (UIWindow* w in _root.view.window.windowScene.windows)
        if (w.layer.speed != static_cast<float>(1 / _slow)) w.layer.speed = static_cast<float>(1 / _slow);
    if (!_then) return;
    const double part = _length > 0 ? MIN((CACurrentMediaTime() - _began) / _length, 1) : 1;
    if (_moving) _moving(part);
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
            Collect(w, name, all);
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

#pragma mark - what a finger does

- (void)scroll:(UIScrollView*)sv to:(CGFloat)y then:(dispatch_block_t)then {
    [sv layoutIfNeeded];
    const CGFloat least = -sv.adjustedContentInset.top, most = MAX(least, sv.contentSize.height - sv.bounds.size.height + sv.adjustedContentInset.bottom);
    const CGFloat from = sv.contentOffset.y, to = MIN(MAX(y, least), most);
    if (!sv || fabs(to - from) < 1) return then();
    // As a flick goes: fast under the finger, then ever slower.
    [self take:0.55 + 0.0012 * fabs(to - from) moving:^(double part) {
        sv.contentOffset = CGPointMake(sv.contentOffset.x, from + (to - from) * (1 - pow(1 - part, 3.2)));
    } then:then];
}

- (void)press:(UIView*)v then:(dispatch_block_t)then {
    if (!v) return [self next];
    UIScrollView* sv = ScrollOf(v.superview);
    const CGRect in = sv ? [v convertRect:v.bounds toView:sv] : CGRectZero;
    if (sv && sv.contentSize.height > sv.bounds.size.height && !CGRectContainsRect(CGRectInset(sv.bounds, -4, 6), in))
        return [self scroll:sv to:CGRectGetMidY(in) - sv.bounds.size.height * 0.55 then:^{ [self touch:v then:then]; }];
    [self touch:v then:then];
}

- (void)touch:(UIView*)v then:(dispatch_block_t)then {
    UIControl* c = [v isKindOfClass:UIControl.class] ? (UIControl*)v : nil;
    [self take:0.3 moving:nil then:^{
        c.highlighted = YES;
        [self take:0.12 moving:nil then:^{
            c.highlighted = NO;
            then();
            if (!self->_then) [self take:0.3 moving:nil then:^{ [self next]; }];  // else `then` goes on by itself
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
    [_marks appendFormat:@"%.3f\t%@\n", (CACurrentMediaTime() - _start) / _slow, step];
    if ([verb isEqualToString:@"say"]) return [self next];
    if ([verb isEqualToString:@"jit"]) {
        gJit = [rest copy];
        [NSNotificationCenter.defaultCenter postNotificationName:VIaSetupDidChange object:nil];
        return [self next];
    }
    if ([verb isEqualToString:@"wait"]) return [self take:rest.doubleValue moving:nil then:^{ [self next]; }];
    if ([verb isEqualToString:@"tap"] || [verb isEqualToString:@"tab"]) {
        UIControl* c = [self control:rest last:[verb isEqualToString:@"tab"]];
        return [self press:c then:^{ [c sendActionsForControlEvents:UIControlEventTouchUpInside]; }];
    }
    if ([verb isEqualToString:@"flip"]) {
        UISwitch* s = (UISwitch*)[self control:rest last:NO];
        return [self press:s then:^{
            if (![s isKindOfClass:UISwitch.class]) return;
            [s setOn:!s.on animated:YES];
            [self take:0.3 moving:nil then:^{  // a page that is made anew has another switch in its place
                [s sendActionsForControlEvents:UIControlEventValueChanged];
                [self next];
            }];
        }];
    }
    if ([verb isEqualToString:@"touch"]) return [self press:[self named:rest last:NO] then:^{}];
    if ([verb isEqualToString:@"pick"]) return [self pick:two.firstObject label:two.lastObject];
    if ([verb isEqualToString:@"slide"]) {
        UISlider* s = (UISlider*)[self control:two.firstObject last:NO];
        if (![s isKindOfClass:UISlider.class]) return [self next];
        const float from = s.value, to = s.minimumValue + (s.maximumValue - s.minimumValue) * two.lastObject.floatValue;
        return [self press:s then:^{
            [self take:1.1 moving:^(double part) {
                s.value = from + (to - from) * static_cast<float>(part * part * part * (part * (part * 6 - 15) + 10));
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
    [self press:b then:^{
        [b performPrimaryAction];
        [self take:1.0 moving:nil then:^{
            [b.contextMenuInteraction dismissMenu];
            [self take:0.4 moving:nil then:^{
                if (!key.empty()) [VIaSettings.shared set:value of:key];
                [self take:0.2 moving:nil then:^{ [self next]; }];
            }];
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
    [_marks writeToFile:[documents stringByAppendingPathComponent:@"tour-marks.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
    [@"done\n" writeToFile:[documents stringByAppendingPathComponent:@"tour-done.txt"] atomically:YES encoding:NSUTF8StringEncoding error:nil];
}

@end

#endif
