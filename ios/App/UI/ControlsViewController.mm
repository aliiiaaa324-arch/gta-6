#import "ControlsViewController.h"

#import <GameController/GameController.h>

#include <algorithm>
#include <string>

#import "Components.h"
#import "PadHub.h"
#include "PadProfile.h"
#import "PadTestView.h"
#import "Settings.h"
#import "Theme.h"
#import "TouchControlsView.h"

// A std::string / C string as an NSString, read as UTF-8 (never nil).
static NSString* U8(const char* c) { return (c ? [NSString stringWithUTF8String:c] : nil) ?: @""; }

using via::app::PadFamily;

// The detail line of a VIaRows status row (title above it), so the battery text can be refreshed in place.
static UILabel* DetailLabelOf(UIView* row) {
    UIStackView* v = (UIStackView*)((UIStackView*)row).arrangedSubviews.lastObject;
    return v.arrangedSubviews.count > 1 ? (UILabel*)v.arrangedSubviews[1] : nil;
}

static VIaGradientButton* SmallButton(NSString* title, NSString* symbol) {
    VIaGradientButton* b = [VIaGradientButton buttonWithTitle:title symbol:symbol style:VIaButtonStyleSecondary];
    UIButtonConfiguration* c = b.configuration;
    c.contentInsets = NSDirectionalEdgeInsetsMake(10, 6, 10, 6);
    c.imagePadding = 4;
    c.titleTextAttributesTransformer = ^NSDictionary*(NSDictionary* in) {
        NSMutableDictionary* d = [in mutableCopy];
        d[NSFontAttributeName] = [VIaTheme font:13 weight:UIFontWeightBold];
        return d;
    };
    b.configuration = c;
    return b;
}

@implementation VIaControlsViewController {
    VIaTouchControlsView* _pad;
    UILabel* _readout;
    VIaGradientButton* _edit;
    BOOL _editing;

    // Hardware gamepad section: rebuilt when a controller connects or goes away.
    UIStackView* _hardwareStack;
    VIaPadTestView* _padView;
    UILabel* _padReadout;
    UILabel* _batteryDetail;
    UILabel* _motionLabel;
    UILabel* _triggerStatus;
    UILabel* _hapticResult;
    CADisplayLink* _link;
    NSInteger _frame;
    NSString* _lastReadout;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [VIaPadHub.shared start];
    [self rebuild];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(padsChanged) name:VIaPadHubDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [VIaPadHub.shared setTesting:YES];  // gyro on, menu buttons handed to the app; read back by the section below
    [self rebuildHardware];
    _link = [CADisplayLink displayLinkWithTarget:self selector:@selector(poll)];
    _link.preferredFrameRateRange = CAFrameRateRangeMake(20, 60, 60);
    [_link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_link invalidate];  // the display link retains its target
    _link = nil;
    for (VIaPad* p in VIaPadHub.shared.pads) [VIaPadHub.shared setTriggerMode:0 forPad:p];  // resistance must not stay on in a game
    [VIaPadHub.shared setTesting:NO];
    [self setEditingLayout:NO];
}

- (void)padsChanged {
    if (self.isViewLoaded && self.view.window) [VIaPadHub.shared setTesting:YES];
    [self rebuildHardware];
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
    [self resetContentWithTitle:@"Controls" subtitle:@"Hardware gamepad  ·  on-screen controls" logo:NO];
    UIStackView* c = self.content;

    _hardwareStack = [UIStackView new];
    _hardwareStack.axis = UILayoutConstraintAxisVertical;
    _hardwareStack.spacing = c.spacing;
    [c addArrangedSubview:_hardwareStack];
    [self rebuildHardware];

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


// ---- hardware gamepad ---------------------------------------------------------------------------------------------------

static NSString* MappingText(PadFamily fam) {
    const auto rows = via::app::mapping_rows(fam);
    const size_t half = (rows.size() + 1) / 2;
    NSMutableArray<NSString*>* lines = [NSMutableArray new];
    for (size_t i = 0; i < half; ++i) {
        char left[64], right[64] = "";
        std::snprintf(left, sizeof left, "%-9s→ %-6s", rows[i].physical.c_str(), rows[i].title.c_str());
        if (i + half < rows.size())
            std::snprintf(right, sizeof right, "%-9s→ %s", rows[i + half].physical.c_str(), rows[i + half].title.c_str());
        // UTF-8 in, UTF-8 out. (NSString's %s reads a C string in the system's legacy encoding, which turned the arrow into ",Üí".)
        [lines addObject:[U8(left) stringByAppendingString:U8(right)]];
    }
    return [lines componentsJoinedByString:@"\n"];
}

static UILabel* MonoLabel(CGFloat size, UIColor* color) {
    UILabel* l = [UILabel new];
    l.font = [VIaTheme mono:size];
    l.textColor = color;
    l.numberOfLines = 0;
    return l;
}

static UILabel* TitleLabel(NSString* text) {
    UILabel* l = [UILabel new];
    l.text = text;
    l.font = [VIaTheme font:16 weight:UIFontWeightMedium];
    l.textColor = VIaTheme.textPrimary;
    return l;
}

- (void)rebuildHardware {
    if (!_hardwareStack) return;
    for (UIView* v in [_hardwareStack.arrangedSubviews copy]) {
        [_hardwareStack removeArrangedSubview:v];
        [v removeFromSuperview];
    }
    _padView = nil, _padReadout = nil, _batteryDetail = nil, _motionLabel = nil, _triggerStatus = nil, _hapticResult = nil;
    _lastReadout = nil;

    VIaPadHub* hub = VIaPadHub.shared;
    VIaPad* pad = hub.primary;
    const PadFamily fam = pad ? static_cast<PadFamily>(pad.family) : PadFamily::DualSense;

    // ---- the controller and the live test
    VIaCardView* hw = [[VIaCardView alloc] initWithTitle:@"Hardware gamepad" symbol:@"gamecontroller.fill"];
    if (!pad) {
        [hw.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"No controller connected"
                                              detail:@"The on-screen controls are used until one connects."]];
        [hw.stack addArrangedSubview:[VIaRows caption:@"PS5 DualSense: hold PS + Create until the light bar blinks, then open iOS Settings > "
                                                       "Bluetooth and tap DualSense Wireless Controller. DualShock 4: hold PS + Share. "
                                                       "Xbox: hold the pairing button on top. Pair once; afterwards the PS or Xbox button "
                                                       "reconnects it."]];
    } else {
        BOOL first = YES;
        for (VIaPad* p in hub.pads) {
            NSString* player = p.playerIndex ? [NSString stringWithFormat:@"  ·  player %ld", (long)p.playerIndex] : @"";
            UIView* row = [VIaRows status:p.simulated ? VIaStatusWarn : VIaStatusOK
                                     text:p.simulated ? [@"SIMULATED  " stringByAppendingString:p.name] : p.name
                                   detail:[NSString stringWithFormat:@"%@  ·  battery %@%@", p.familyName, p.batteryText, player]];
            if (first) _batteryDetail = DetailLabelOf(row);
            first = NO;
            [hw.stack addArrangedSubview:row];
        }
        if (pad.simulated)
            [hw.stack addArrangedSubview:[VIaRows caption:@"Simulator screenshot input: a fixed pose, no controller is attached. "
                                                           "This pad exists only in Simulator builds started with -via-demo-pad."]];
    }
    _padView = [VIaPadTestView new];
    _padView.translatesAutoresizingMaskIntoConstraints = NO;
    _padView.family = static_cast<NSInteger>(fam);
    _padView.connected = pad != nil;
    [_padView.heightAnchor constraintEqualToAnchor:_padView.widthAnchor multiplier:128.0 / 240.0].active = YES;
    [hw.stack addArrangedSubview:_padView];
    _padReadout = MonoLabel(12, VIaTheme.textSecondary);
    _padReadout.text = pad ? @" " : @"Connect a controller to test it here.";
    [hw.stack addArrangedSubview:_padReadout];
    [_hardwareStack addArrangedSubview:hw];

    // ---- what the title receives
    VIaCardView* map = [[VIaCardView alloc] initWithTitle:pad ? @"What the title receives" : @"What the title receives (DualSense)"
                                                   symbol:@"arrow.left.arrow.right"];
    UILabel* m = MonoLabel(13, VIaTheme.textPrimary);
    m.text = MappingText(fam);
    [map.stack addArrangedSubview:m];
    const std::vector<std::string> unsent = via::app::not_sent_to_title(fam);
    if (!unsent.empty()) {
        NSMutableArray<NSString*>* names = [NSMutableArray new];
        for (const std::string& n : unsent) [names addObject:@(n.c_str())];
        [map.stack addArrangedSubview:[VIaRows caption:[NSString stringWithFormat:@"Not sent to the title: %@.",
                                                         [names componentsJoinedByString:@", "]]]];
    }
    [map.stack addArrangedSubview:[VIaRows caption:@"The title reads the pad through its GameInput layer (the GameController backend of the "
                                                    "engine). The title does not run in this build yet, so nothing is played with it: the "
                                                    "test above shows the values that layer hands the title."]];
    [_hardwareStack addArrangedSubview:map];

    // ---- features of the controller (tests of the controller itself)
    if (pad && (pad.hasLight || pad.hasHaptics || pad.hasAdaptiveTriggers || pad.hasMotion)) {
        VIaCardView* ex = [[VIaCardView alloc] initWithTitle:[NSString stringWithFormat:@"%@ features", pad.familyName]
                                                      symbol:@"sparkles"];
        const via::app::Labels& names = via::app::labels_for(fam);
        if (pad.hasLight) {
            [ex.stack addArrangedSubview:TitleLabel(@"Light bar")];
            const struct { uint32_t rgb; NSString* name; } colours[] = {{0x8B5CF6, @"Violet"}, {0x22D3EE, @"Cyan"}, {0x4ADE80, @"Green"},
                                                                       {0xFBBF24, @"Amber"},  {0xF87171, @"Red"},  {0xFFFFFF, @"White"}};
            UIStackView* chips = [UIStackView new];
            chips.spacing = 14;
            chips.alignment = UIStackViewAlignmentCenter;
            for (const auto& c : colours) {
                UIButton* b = [UIButton buttonWithType:UIButtonTypeCustom];
                b.backgroundColor = [VIaTheme hex:c.rgb alpha:1];
                b.layer.cornerRadius = 17;
                b.layer.borderWidth = 1.5;
                b.layer.borderColor = VIaTheme.stroke.CGColor;
                b.accessibilityLabel = [NSString stringWithFormat:@"Light bar %@", c.name];
                [b.widthAnchor constraintEqualToConstant:34].active = YES;
                [b.heightAnchor constraintEqualToConstant:34].active = YES;
                [b addTarget:self action:@selector(lightTapped:) forControlEvents:UIControlEventTouchUpInside];
                [chips addArrangedSubview:b];
            }
            UIView* spacer = [UIView new];
            [spacer setContentHuggingPriority:UILayoutPriorityDefaultLow forAxis:UILayoutConstraintAxisHorizontal];
            [chips addArrangedSubview:spacer];
            [ex.stack addArrangedSubview:chips];
        }
        if (pad.hasHaptics) {
            if (pad.hasLight) [ex.stack addArrangedSubview:[VIaRows separator]];
            [ex.stack addArrangedSubview:TitleLabel(@"Vibration test")];
            NSArray<NSString*>* titles = @[ @"Left grip", @"Right grip", [NSString stringWithFormat:@"%@ trigger", U8(names.left_trigger)],
                                            [NSString stringWithFormat:@"%@ trigger", U8(names.right_trigger)] ];
            NSArray<NSString*>* places = @[ GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle, GCHapticsLocalityLeftTrigger,
                                            GCHapticsLocalityRightTrigger ];
            UIStackView* row = [UIStackView new];
            row.spacing = 8;
            row.distribution = UIStackViewDistributionFillEqually;
            for (NSUInteger i = 0; i < titles.count; ++i) {
                VIaGradientButton* b = SmallButton(titles[i], nil);
                b.tag = static_cast<NSInteger>(i);
                b.enabled = [pad.hapticLocalities containsObject:places[i]];
                [b addTarget:self action:@selector(hapticTapped:) forControlEvents:UIControlEventTouchUpInside];
                [row addArrangedSubview:b];
            }
            [ex.stack addArrangedSubview:row];
            _hapticResult = [VIaRows caption:@"Tap one to feel it. A greyed one is a motor this controller does not report."];
            [ex.stack addArrangedSubview:_hapticResult];
        }
        if (pad.hasAdaptiveTriggers) {
            [ex.stack addArrangedSubview:[VIaRows separator]];
            [ex.stack addArrangedSubview:TitleLabel(@"Adaptive triggers")];
            UISegmentedControl* seg = [[UISegmentedControl alloc] initWithItems:@[ @"Off", @"Resistance", @"Weapon", @"Vibration" ]];
            seg.selectedSegmentIndex = 0;
            seg.selectedSegmentTintColor = VIaTheme.accentA;
            [seg setTitleTextAttributes:@{NSForegroundColorAttributeName : UIColor.whiteColor} forState:UIControlStateSelected];
            [seg setTitleTextAttributes:@{NSForegroundColorAttributeName : VIaTheme.textSecondary} forState:UIControlStateNormal];
            [seg addTarget:self action:@selector(triggerModeChanged:) forControlEvents:UIControlEventValueChanged];
            [ex.stack addArrangedSubview:seg];
            _triggerStatus = MonoLabel(12, VIaTheme.textSecondary);
            _triggerStatus.text = [hub triggerStatusForPad:pad];
            [ex.stack addArrangedSubview:_triggerStatus];
        }
        if (pad.hasMotion) {
            [ex.stack addArrangedSubview:[VIaRows separator]];
            [ex.stack addArrangedSubview:TitleLabel(@"Motion sensors")];
            _motionLabel = MonoLabel(12, VIaTheme.textSecondary);
            _motionLabel.text = @" ";
            [ex.stack addArrangedSubview:_motionLabel];
        }
        NSArray<NSString*>* report = hub.systemButtonReport;
        if (report.count) {
            [ex.stack addArrangedSubview:[VIaRows separator]];
            [ex.stack addArrangedSubview:TitleLabel(@"Menu buttons")];
            for (NSString* line in report) [ex.stack addArrangedSubview:[VIaRows caption:line]];
        }
        [ex.stack addArrangedSubview:[VIaRows caption:@"These test the controller itself. The title uses the vibration motors; the light bar, "
                                                       "adaptive triggers and motion sensors are not read by it."]];
        [_hardwareStack addArrangedSubview:ex];
    }
}

- (void)poll {
    VIaPadHub* hub = VIaPadHub.shared;
    VIaPad* pad = hub.primary;
    if (!pad || !_padView) return;
    const VIaPadSample s = [hub sampleForPad:pad];
    [_padView setSample:s];
    const PadFamily fam = static_cast<PadFamily>(pad.family);
    via::app::PadState st;
    st.buttons = s.buttons, st.lx = s.lx, st.ly = s.ly, st.rx = s.rx, st.ry = s.ry, st.lt = s.lt, st.rt = s.rt;
    NSMutableString* text = [NSMutableString stringWithFormat:@"%@\nL %@    R %@", U8(via::app::describe_pressed(st, fam).c_str()),
                                                              U8(via::app::stick_text(s.lx, s.ly).c_str()),
                                                              U8(via::app::stick_text(s.rx, s.ry).c_str())];
    NSMutableArray<NSString*>* extra = [NSMutableArray new];
    if (s.guide) [extra addObject:@"home button"];
    if (s.touchpadClick) [extra addObject:@"touchpad click"];
    if (s.finger[0].active || s.finger[1].active)
        [extra addObject:[NSString stringWithFormat:@"touchpad %d finger%@", (s.finger[0].active ? 1 : 0) + (s.finger[1].active ? 1 : 0),
                                                    s.finger[0].active && s.finger[1].active ? @"s" : @""]];
    if (extra.count) [text appendFormat:@"\nnot sent: %@", [extra componentsJoinedByString:@", "]];
    if (![text isEqualToString:_lastReadout]) {
        _lastReadout = [text copy];
        _padReadout.text = text;
    }
    if (_motionLabel) {
        _motionLabel.text = s.hasMotion
            ? [NSString stringWithFormat:@"gyro %+.2f %+.2f %+.2f rad/s\ngravity %+.2f %+.2f %+.2f g", s.gyro[0], s.gyro[1], s.gyro[2],
                                         s.gravity[0], s.gravity[1], s.gravity[2]]
            : @"sensors not reporting";
    }
    if (++_frame % 30 == 0) {  // slow things: battery and the trigger state
        [pad refreshBattery];
        _batteryDetail.text = [NSString stringWithFormat:@"%@  ·  battery %@%@", pad.familyName, pad.batteryText,
                                                          pad.playerIndex ? [NSString stringWithFormat:@"  ·  player %ld", (long)pad.playerIndex] : @""];
        if (_triggerStatus) _triggerStatus.text = [hub triggerStatusForPad:pad];
    }
}

- (void)lightTapped:(UIButton*)b {
    VIaPad* pad = VIaPadHub.shared.primary;
    if (pad) [VIaPadHub.shared setLightColor:b.backgroundColor forPad:pad];
}

- (void)hapticTapped:(UIButton*)b {
    VIaPad* pad = VIaPadHub.shared.primary;
    if (!pad) return;
    NSArray<NSString*>* places = @[ GCHapticsLocalityLeftHandle, GCHapticsLocalityRightHandle, GCHapticsLocalityLeftTrigger,
                                    GCHapticsLocalityRightTrigger ];
    __weak VIaControlsViewController* weak = self;
    [VIaPadHub.shared playHapticsAt:places[b.tag] forPad:pad completion:^(NSString* result) {
        VIaControlsViewController* strong = weak;
        if (strong) strong->_hapticResult.text = result;
    }];
}

- (void)triggerModeChanged:(UISegmentedControl*)seg {
    VIaPad* pad = VIaPadHub.shared.primary;
    if (!pad) return;
    NSString* result = [VIaPadHub.shared setTriggerMode:seg.selectedSegmentIndex forPad:pad];
    _triggerStatus.text = result;
}

- (void)toggleEdit { [self setEditingLayout:!_editing]; }
- (void)resetTapped { [_pad resetLayout]; }
- (void)touchToggled:(UISwitch*)s { VIaSettings.shared.touchControlsEnabled = s.on; }
- (void)hapticsToggled:(UISwitch*)s { VIaSettings.shared.haptics = s.on; }
- (void)opacityChanged:(UISlider*)s { VIaSettings.shared.controlOpacity = s.value; [_pad reloadFromSettings]; }
- (void)sizeChanged:(UISlider*)s { VIaSettings.shared.controlScale = s.value; [_pad setNeedsLayout]; }
@end
