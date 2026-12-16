#import "ControlsViewController.h"

#import <GameController/GameController.h>

#import "Components.h"
#import "Settings.h"
#import "Theme.h"
#import "TouchControlsView.h"

@implementation VIaControlsViewController {
    VIaTouchControlsView* _pad;
    UILabel* _readout;
    UILabel* _hardware;
    VIaGradientButton* _edit;
    BOOL _editing;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [self rebuild];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(updateHardware)
                                               name:GCControllerDidConnectNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(updateHardware)
                                               name:GCControllerDidDisconnectNotification object:nil];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [self setEditingLayout:NO];
}

- (void)setEditingLayout:(BOOL)on {
    _editing = on;
    _pad.editing = on;
    UIButtonConfiguration* c = _edit.configuration;
    c.title = on ? @"Done" : @"Edit layout";
    c.image = [UIImage systemImageNamed:on ? @"checkmark" : @"arrow.up.and.down.and.arrow.left.and.right"
                      withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:16 weight:UIImageSymbolWeightBold]];
    _edit.configuration = c;
}

- (void)rebuild {
    [self resetContentWithTitle:@"Controls" subtitle:@"On-screen gamepad  ·  multi-touch" logo:NO];
    UIStackView* c = self.content;

    // ---- preview
    VIaCardView* prev = [[VIaCardView alloc] initWithTitle:@"Preview" symbol:@"hand.tap.fill"];
    UIView* screen = [UIView new];
    screen.layer.cornerRadius = 14;
    screen.layer.cornerCurve = kCACornerCurveContinuous;
    screen.clipsToBounds = YES;
    CAGradientLayer* g = [CAGradientLayer layer];
    g.colors = @[ (id)[VIaTheme hex:0x0E1424 alpha:1].CGColor, (id)[VIaTheme hex:0x1B1740 alpha:1].CGColor ];
    g.frame = CGRectMake(0, 0, 4000, 4000);
    [screen.layer insertSublayer:g atIndex:0];
    _pad = [VIaTouchControlsView new];
    _pad.translatesAutoresizingMaskIntoConstraints = NO;
    [screen addSubview:_pad];
    [NSLayoutConstraint activateConstraints:@[
        [_pad.topAnchor constraintEqualToAnchor:screen.topAnchor], [_pad.bottomAnchor constraintEqualToAnchor:screen.bottomAnchor],
        [_pad.leadingAnchor constraintEqualToAnchor:screen.leadingAnchor], [_pad.trailingAnchor constraintEqualToAnchor:screen.trailingAnchor],
        [screen.heightAnchor constraintEqualToAnchor:screen.widthAnchor multiplier:9.0 / 19.5],
    ]];
    __weak VIaControlsViewController* weak = self;
    _pad.onChange = ^(VIaPadState s) { [weak showState:s]; };
    [prev.stack addArrangedSubview:screen];
    _readout = [UILabel new];
    _readout.font = [VIaTheme mono:12];
    _readout.textColor = VIaTheme.textSecondary;
    _readout.numberOfLines = 2;
    [prev.stack addArrangedSubview:_readout];
    [self showState:_pad.state];

    _edit = [VIaGradientButton buttonWithTitle:@"Edit layout" symbol:@"arrow.up.and.down.and.arrow.left.and.right"
                                         style:VIaButtonStyleSecondary];
    [_edit addTarget:self action:@selector(toggleEdit) forControlEvents:UIControlEventTouchUpInside];
    VIaGradientButton* reset = [VIaGradientButton buttonWithTitle:@"Reset" symbol:@"arrow.counterclockwise" style:VIaButtonStyleSecondary];
    [reset addTarget:self action:@selector(resetTapped) forControlEvents:UIControlEventTouchUpInside];
    [reset setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* br = [[UIStackView alloc] initWithArrangedSubviews:@[ _edit, reset ]];
    br.spacing = 10;
    [prev.stack addArrangedSubview:br];
    [c addArrangedSubview:prev];

    // ---- settings
    VIaSettings* s = VIaSettings.shared;
    VIaCardView* set = [[VIaCardView alloc] initWithTitle:@"On-screen controls" symbol:@"slider.horizontal.3"];
    [set.stack addArrangedSubview:[self switchRow:@"Show on-screen controls" on:s.touchControlsEnabled action:@selector(touchToggled:)]];
    [set.stack addArrangedSubview:[VIaRows separator]];
    [set.stack addArrangedSubview:[self switchRow:@"Haptic feedback" on:s.haptics action:@selector(hapticsToggled:)]];
    [set.stack addArrangedSubview:[VIaRows separator]];
    [set.stack addArrangedSubview:[self sliderRow:@"Opacity" min:0.2 max:1.0 value:s.controlOpacity action:@selector(opacityChanged:)]];
    [set.stack addArrangedSubview:[self sliderRow:@"Size" min:0.7 max:1.4 value:s.controlScale action:@selector(sizeChanged:)]];
    [c addArrangedSubview:set];

    // ---- hardware
    VIaCardView* hw = [[VIaCardView alloc] initWithTitle:@"Hardware gamepad" symbol:@"gamecontroller"];
    _hardware = [UILabel new];
    _hardware.numberOfLines = 0;
    _hardware.font = [VIaTheme font:15 weight:UIFontWeightSemibold];
    _hardware.textColor = VIaTheme.textPrimary;
    [hw.stack addArrangedSubview:_hardware];
    [hw.stack addArrangedSubview:[VIaRows caption:@"A connected Xbox, PlayStation or MFi controller replaces the on-screen controls automatically."]];
    [c addArrangedSubview:hw];
    [self updateHardware];
}

- (UIView*)switchRow:(NSString*)title on:(BOOL)on action:(SEL)sel {
    UILabel* l = [UILabel new];
    l.text = title;
    l.font = [VIaTheme font:16 weight:UIFontWeightMedium];
    l.textColor = VIaTheme.textPrimary;
    UISwitch* sw = [UISwitch new];
    sw.on = on;
    sw.onTintColor = VIaTheme.accentA;
    [sw addTarget:self action:sel forControlEvents:UIControlEventValueChanged];
    UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ l, sw ]];
    h.alignment = UIStackViewAlignmentCenter;
    return h;
}

- (UIView*)sliderRow:(NSString*)title min:(double)min max:(double)max value:(double)v action:(SEL)sel {
    UILabel* l = [UILabel new];
    l.text = title;
    l.font = [VIaTheme font:16 weight:UIFontWeightMedium];
    l.textColor = VIaTheme.textPrimary;
    [l.widthAnchor constraintEqualToConstant:84].active = YES;
    UISlider* sl = [UISlider new];
    sl.minimumValue = min;
    sl.maximumValue = max;
    sl.value = v;
    sl.minimumTrackTintColor = VIaTheme.accentA;
    [sl addTarget:self action:sel forControlEvents:UIControlEventValueChanged];
    UIStackView* h = [[UIStackView alloc] initWithArrangedSubviews:@[ l, sl ]];
    h.spacing = 12;
    h.alignment = UIStackViewAlignmentCenter;
    return h;
}

- (void)showState:(VIaPadState)s {
    NSMutableArray* names = [NSMutableArray new];
    const struct { uint32_t m; const char* n; } map[] = {{VIaPadA, "A"}, {VIaPadB, "B"}, {VIaPadX, "X"}, {VIaPadY, "Y"},
        {VIaPadLB, "LB"}, {VIaPadRB, "RB"}, {VIaPadStart, "MENU"}, {VIaPadBack, "VIEW"}};
    for (const auto& e : map) if (s.buttons & e.m) [names addObject:@(e.n)];
    if (s.lt > 0.5f) [names addObject:@"LT"];
    if (s.rt > 0.5f) [names addObject:@"RT"];
    _readout.text = [NSString stringWithFormat:@"L %+.2f %+.2f   R %+.2f %+.2f\nbuttons: %@", s.lx, s.ly, s.rx, s.ry,
                                               names.count ? [names componentsJoinedByString:@" "] : @"none"];
}

- (void)updateHardware {
    NSArray<GCController*>* cs = GCController.controllers;
    if (!cs.count) {
        _hardware.text = @"None connected";
        _hardware.textColor = VIaTheme.textSecondary;
        return;
    }
    NSMutableArray* n = [NSMutableArray new];
    for (GCController* gc in cs) [n addObject:gc.vendorName ?: @"Controller"];
    _hardware.text = [NSString stringWithFormat:@"Connected: %@", [n componentsJoinedByString:@", "]];
    _hardware.textColor = VIaTheme.ok;
}

- (void)toggleEdit { [self setEditingLayout:!_editing]; }
- (void)resetTapped { [_pad resetLayout]; }
- (void)touchToggled:(UISwitch*)s { VIaSettings.shared.touchControlsEnabled = s.on; }
- (void)hapticsToggled:(UISwitch*)s { VIaSettings.shared.haptics = s.on; }
- (void)opacityChanged:(UISlider*)s { VIaSettings.shared.controlOpacity = s.value; [_pad reloadFromSettings]; }
- (void)sizeChanged:(UISlider*)s { VIaSettings.shared.controlScale = s.value; [_pad setNeedsLayout]; }
@end
