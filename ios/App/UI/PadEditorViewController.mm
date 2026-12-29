#import "PadEditorViewController.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "Settings.h"
#import "TouchControlsView.h"

#include <algorithm>

using via::app::ns_of;
using via::app::PadButton;
using via::app::PadInput;
using via::app::PadPlace;
using via::app::std_of;

static CGFloat U(CGFloat n) { return n * VIaTheme.unit; }

@implementation VIaPadEditorViewController {
    VIaTouchControlsView* _pad;
    UIView* _panel;
    UIStackView* _rows;
}

+ (void)editOver:(UIViewController*)page done:(void (^)(VIaPadEditorViewController*))shown {
    VIaPadEditorViewController* editor = [VIaPadEditorViewController new];
    editor.modalPresentationStyle = UIModalPresentationFullScreen;
    editor.modalTransitionStyle = UIModalTransitionStyleCrossDissolve;
    [page presentViewController:editor animated:YES completion:^{
        if (shown) shown(editor);
    }];
}

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = VIaTheme.background;
    __weak VIaPadEditorViewController* weak = self;
    _pad = [VIaTouchControlsView new];
    _pad.editing = YES;
    _pad.chose = ^(NSString*) { [weak fill]; };
    _pad.dragging = ^(BOOL on) { [weak fade:on]; };
    [self.view addSubview:_pad];
    _panel = [UIView new];
    _panel.backgroundColor = [VIaTheme.card colorWithAlphaComponent:0.94];
    _panel.layer.borderWidth = 1;
    _panel.layer.borderColor = VIaTheme.stroke.CGColor;
    [self.view addSubview:_panel];
    _rows = [UIStackView new];
    _rows.axis = UILayoutConstraintAxisVertical;
    _rows.translatesAutoresizingMaskIntoConstraints = NO;
    [_panel addSubview:_rows];
    [NSLayoutConstraint activateConstraints:@[
        [_rows.topAnchor constraintEqualToAnchor:_panel.topAnchor constant:U(10)],
        [_rows.leadingAnchor constraintEqualToAnchor:_panel.leadingAnchor constant:U(14)],
        [_rows.trailingAnchor constraintEqualToAnchor:_panel.trailingAnchor constant:-U(14)],
    ]];
    [self fill];
}

- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    const CGSize s = self.view.bounds.size;
    _pad.frame = self.view.bounds;
    const CGFloat w = MIN(U(292), s.width * 0.34);  // between the stick and the buttons at the right
    const CGFloat h = [_rows systemLayoutSizeFittingSize:CGSizeMake(w - U(28), 0) withHorizontalFittingPriority:UILayoutPriorityRequired
                                 verticalFittingPriority:UILayoutPriorityFittingSizeLevel].height + U(20);
    _panel.frame = CGRectMake(s.width * 0.485 - w / 2, MAX(s.height * 0.15, (s.height * 1.1 - h) / 2), w, h);
}

- (void)fade:(BOOL)on {
    [UIView animateWithDuration:0.15 animations:^{ self->_panel.alpha = on ? 0.12 : 1; }];
}

- (const PadButton*)chosen {
    const auto& all = via::app::pad_buttons(_pad.driving);
    const std::string id = std_of(_pad.chosen);
    const auto it = std::find_if(all.begin(), all.end(), [&](const PadButton& b) { return b.id == id; });
    return it == all.end() ? nullptr : &*it;
}

- (void)change:(void (^)(PadPlace& p))how {
    const PadButton* b = [self chosen];
    if (!b) return;
    PadPlace p = [VIaSettings.shared placeOf:*b];
    how(p);
    [VIaSettings.shared setPlace:p of:*b];
    [_pad reloadFromSettings];
}

static NSString* Percent(double v) { return [NSString stringWithFormat:@"%.0f%%", v * 100]; }

- (void)fill {
    for (UIView* v in [_rows.arrangedSubviews copy]) [v removeFromSuperview];
    __weak VIaPadEditorViewController* weak = self;
    VIaTouchControlsView* pad = _pad;
    VIaSettings* s = VIaSettings.shared;
    const PadButton* b = [self chosen];

    UILabel* title = [UILabel new];
    title.attributedText = [VIaTheme heading:b ? ns_of(b->name) : @"Buttons" size:U(18) color:VIaTheme.textPrimary];
    UIButton* done = [VIaButton buttonWithTitle:@"Done" symbol:nil style:VIaButtonStylePrimary tapped:^(UIView*) {
        void (^closed)(void) = weak.closed;
        [weak dismissViewControllerAnimated:YES completion:closed];
    }];
    [done setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    UIStackView* head = [[UIStackView alloc] initWithArrangedSubviews:@[ title, done ]];
    head.alignment = UIStackViewAlignmentCenter;
    [_rows addArrangedSubview:head];
    [_rows setCustomSpacing:U(6) afterView:head];

    NSMutableArray<UIView*>* rows = [NSMutableArray new];
    if (b) {
        const PadPlace p = [s placeOf:*b];
        [rows addObject:[VIaRows slider:@"Size" detail:nil from:via::app::kLeastPadScale to:via::app::kMostPadScale value:p.scale text:^(double v) { return Percent(v); }
                                changed:^(double v) { [weak change:^(PadPlace& q) { q.scale = v; }]; }]];
        const std::vector<PadInput>& inputs = via::app::choosable_inputs();
        const auto at = std::find(inputs.begin(), inputs.end(), p.input);
        if (at != inputs.end()) {
            NSMutableArray<NSString*>* names = [NSMutableArray new];
            for (const PadInput i : inputs) [names addObject:ns_of(via::app::input_name(i))];
            [rows addObject:[VIaRows row:@"Presses" detail:nil end:[VIaRows button:ns_of(via::app::input_name(p.input)) values:names selected:at - inputs.begin() changed:^(NSInteger i) {
                [weak change:^(PadPlace& q) { q.input = via::app::choosable_inputs()[static_cast<size_t>(i)]; }];
            }]]];
        }
        if (b->input != PadInput::AppMenu)
            [rows addObject:[VIaRows toggle:@"Shown" on:!p.hidden changed:^(BOOL on) { [weak change:^(PadPlace& q) { q.hidden = !on; }]; }]];
    } else {
        [rows addObject:[VIaRows row:@"Layout" detail:nil end:[VIaRows button:pad.driving ? @"Driving" : @"Walking" values:@[ @"Walking", @"Driving" ] selected:pad.driving
                                                                     changed:^(NSInteger i) { pad.driving = i == 1; }]]];
        [rows addObject:[VIaRows slider:@"All sizes" detail:nil from:0.7 to:1.4 value:s.controlScale text:^(double v) { return Percent(v); } changed:^(double v) {
            VIaSettings.shared.controlScale = v;
            [pad setNeedsLayout];
        }]];
        [rows addObject:[VIaRows row:@"All as they were" detail:nil end:[VIaRows button:@"Reset" tapped:^(UIView*) {
            [VIaSettings.shared resetPlaces];
            [pad reloadFromSettings];
            [weak fill];
        }]]];
    }
    for (UIView* row in rows) {
        [_rows addArrangedSubview:[VIaRows separator]];
        [_rows addArrangedSubview:row];
    }
    [_rows addArrangedSubview:[VIaRows separator]];
    UILabel* hint = [VIaRows caption:b ? @"Drag it to move it. Tap an empty place for all of them." : @"Tap a button to change it, drag it to move it."];
    [_rows setCustomSpacing:U(8) afterView:_rows.arrangedSubviews.lastObject];
    [_rows addArrangedSubview:hint];
    [self.view setNeedsLayout];
}

- (void)choose:(NSString*)button size:(double)scale {
    _pad.chosen = button;
    if (![self chosen] && [button hasPrefix:@"d."] != _pad.driving) _pad.driving = !_pad.driving;
    if (scale > 0) [self change:^(PadPlace& p) { p.scale = scale; }];
    [self fill];
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }
@end
