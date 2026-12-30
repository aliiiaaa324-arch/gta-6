#import "ControlsViewController.h"

#import <GameController/GameController.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <string>

#import "Components.h"
#import "DeviceFacts.h"
#import "PadHub.h"
#import "LogBuffer.h"
#include "PadLayout.h"
#include "PadProfile.h"
#import "PadTestView.h"
#import "RootViewController.h"
#import "Settings.h"
#import "Theme.h"

// A std::string / C string as an NSString, read as UTF-8 (never nil).
static NSString* U8(const char* c) { return (c ? [NSString stringWithUTF8String:c] : nil) ?: @""; }

using via::app::PadFamily;

// The detail line of a VIaRows status row (title above it), so the battery text can be refreshed in place.
static UILabel* DetailLabelOf(UIView* row) {
    UIStackView* v = (UIStackView*)((UIStackView*)row).arrangedSubviews.lastObject;
    return v.arrangedSubviews.count > 1 ? (UILabel*)v.arrangedSubviews[1] : nil;
}

static VIaButton* SmallButton(NSString* title, NSString* symbol) {
    VIaButton* b = [VIaButton buttonWithTitle:title symbol:symbol style:VIaButtonStyleSecondary];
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

@interface VIaControlsViewController () <UIDocumentPickerDelegate>
@end

@implementation VIaControlsViewController {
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
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(padsChanged) name:VIaPadHubDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [VIaPadHub.shared setTesting:YES];  // gyro on, menu buttons handed to the app; read back by the page
    [super viewWillAppear:animated];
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
}

- (void)padsChanged {
    if (self.isViewLoaded && self.view.window) [VIaPadHub.shared setTesting:YES];
    [self rebuildHardware];
}

- (NSArray<NSString*>*)sections { return @[ @"On-screen", @"Controller" ]; }

- (void)rebuild {
    [self resetContentUnder:nil end:nil];
    _hardwareStack = nil;
    if ([self.sectionName isEqualToString:@"On-screen"]) return [self showOnScreen];
    _hardwareStack = [UIStackView new];
    _hardwareStack.axis = UILayoutConstraintAxisVertical;
    _hardwareStack.spacing = self.content.spacing;
    [self.content addArrangedSubview:_hardwareStack];
    [self rebuildHardware];
}

- (void)showOnScreen {
    __weak VIaControlsViewController* weak = self;
    VIaSettings* s = VIaSettings.shared;
    NSString* (^percent)(double) = ^(double v) { return [NSString stringWithFormat:@"%.0f%%", v * 100]; };
    [self addRows:@[
        [VIaRows row:@"Size and place of each button" detail:@"For walking and for driving: larger, smaller, somewhere else, hidden, or another input." end:
            [VIaButton buttonWithTitle:@"Edit" symbol:nil style:VIaButtonStylePrimary tapped:^(UIView*) { [[VIaRootViewController over:weak] editButtons]; }]],
        [VIaRows row:@"A layout from a file" detail:@"The controls.json of BareMetal VI: its places and sizes for walking and for driving." end:
            [VIaRows button:@"Choose" tapped:^(UIView*) { [weak chooseLayout]; }]],
        [VIaRows toggle:@"On-screen buttons" detail:@"They make way when a controller connects." on:s.touchControlsEnabled changed:^(BOOL on) { VIaSettings.shared.touchControlsEnabled = on; }],
        [VIaRows slider:@"All sizes" detail:nil from:0.7 to:1.4 value:s.controlScale text:percent changed:^(double v) { VIaSettings.shared.controlScale = v; }],
        [VIaRows slider:@"Opacity" detail:nil from:0.2 to:1 value:s.controlOpacity text:percent changed:^(double v) { VIaSettings.shared.controlOpacity = v; }],
        [VIaRows slider:@"Camera speed" detail:@"A drag on the free part of the screen turns the camera." from:0.4 to:2.5 value:s.cameraSpeed text:percent changed:^(double v) { VIaSettings.shared.cameraSpeed = v; }],
        [VIaRows toggle:@"Aim stays on" detail:@"One tap aims, the next one stops." on:s.aimStays changed:^(BOOL on) { VIaSettings.shared.aimStays = on; }],
        [VIaRows toggle:@"Vibration under the finger" detail:nil on:s.haptics changed:^(BOOL on) { VIaSettings.shared.haptics = on; }],
    ]];
    [self.content addArrangedSubview:[VIaRows caption:@"The inputs are the usual ones of the series. If one does something else in the game, change it under Edit."]];
}

- (void)chooseLayout {
    UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeJSON ] asCopy:YES];
    picker.delegate = self;
    [self presentViewController:picker animated:YES completion:nil];
}

- (void)documentPicker:(UIDocumentPickerViewController*)picker didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
    NSURL* const file = urls.firstObject;
    if (!file) return;
    NSString* const said = [self takeLayout:file];
    [VIaLog add:@"Layout from %@: %@", file.lastPathComponent, said];
    [self rebuild];
    UIAlertController* a = [UIAlertController alertControllerWithTitle:file.lastPathComponent message:said preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self dismissViewControllerAnimated:YES completion:^{ [self presentViewController:a animated:YES completion:nil]; }];
}

static id Of(Class kind, id value) { return [value isKindOfClass:kind] ? value : nil; }
static NSDictionary* DictionaryIn(NSDictionary* d, NSString* key) { return Of(NSDictionary.class, d[key]); }
static NSNumber* NumberIn(NSDictionary* d, NSString* key) { return Of(NSNumber.class, d[key]); }

// What became of it, for the person.
- (NSString*)takeLayout:(NSURL*)file {
    NSNumber* bytes = nil;
    [file getResourceValue:&bytes forKey:NSURLFileSizeKey error:nil];
    NSData* const data = bytes.unsignedLongLongValue > (4u << 20) ? nil : [NSData dataWithContentsOfURL:file];
    NSDictionary* const all = data ? Of(NSDictionary.class, [NSJSONSerialization JSONObjectWithData:data options:0 error:nil]) : nil;
    NSDictionary* const scenes = DictionaryIn(all, @"contexts");
    std::vector<via::app::ForeignButton> buttons;
    for (NSString* scene in @[ @"onFoot", @"car" ])
        for (id each in Of(NSArray.class, scenes[scene]) ?: @[]) {
            NSDictionary* const b = Of(NSDictionary.class, each);
            NSString* const name = Of(NSString.class, b[@"id"]);
            NSString* const from = Of(NSString.class, b[@"from"]);
            if (!name || !from) continue;
            buttons.push_back({via::app::std_of(scene), via::app::std_of(name), via::app::std_of(from), NumberIn(b, @"x").doubleValue, NumberIn(b, @"y").doubleValue,
                               NumberIn(b, @"size").doubleValue, !NumberIn(b, @"shown") || NumberIn(b, @"shown").boolValue, [b[@"kind"] isEqual:@"pedal"]});
        }
    const via::app::TakenLayout taken = via::app::taken_layout(buttons);
    if (taken.places.empty()) return @"There is no layout in this file. Nothing was changed.";

    VIaSettings* const s = VIaSettings.shared;
    for (const bool driving : {false, true})
        for (const via::app::PadButton& b : via::app::pad_buttons(driving))
            for (const auto& [name, place] : taken.places)
                if (name == b.id) {
                    via::app::PadPlace p = place;
                    p.input = [s placeOf:b].input;
                    [s setPlace:p of:b];
                }
    NSDictionary* const options = DictionaryIn(all, @"options");
    const auto within = [](NSNumber* n, double least, double most) { return MIN(MAX(n.doubleValue, least), most); };
    if (NSNumber* n = NumberIn(options, @"scale")) s.controlScale = within(n, 0.7, 1.4);
    if (NSNumber* n = NumberIn(options, @"opacity")) s.controlOpacity = within(n, 0.2, 1);
    if (NSNumber* n = NumberIn(DictionaryIn(options, @"look"), @"x")) s.cameraSpeed = within(n, 0.4, 2.5);
    if (NSNumber* n = NumberIn(options, @"haptics")) s.haptics = n.boolValue;
    for (id each in Of(NSArray.class, scenes[@"onFoot"]) ?: @[])
        if (NSDictionary* b = Of(NSDictionary.class, each); [b[@"id"] isEqual:@"aim"] && Of(NSString.class, b[@"mode"])) s.aimStays = [b[@"mode"] isEqual:@"toggle"];
    NSMutableString* said = [NSMutableString stringWithFormat:@"%zu buttons have their places and sizes from this file. Reset under Edit brings the usual ones back.", taken.places.size()];
    if (!taken.without.empty()) {
        NSMutableArray<NSString*>* names = [NSMutableArray new];
        for (const std::string& n : taken.without) [names addObject:via::app::ns_of(n)];
        [said appendFormat:@"\n\nLeft out, as this app has no such button there: %@.", [names componentsJoinedByString:@", "]];
    }
    return said;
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
                                                    "engine). The test above shows the values that layer hands the title."]];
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
                VIaButton* b = SmallButton(titles[i], nil);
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

@end
