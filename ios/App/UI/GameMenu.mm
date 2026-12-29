#import "GameMenu.h"

#import "CodeViewController.h"
#import "Components.h"
#import "DeveloperMode.h"
#import "OptionRows.h"
#import "PadEditorViewController.h"
#import "Settings.h"
#import "SettingsViewController.h"

@implementation VIaGameMenu {
    UIStackView* _rows;
}

- (instancetype)init {
    if ((self = [super initWithNibName:nil bundle:nil])) {
        self.modalPresentationStyle = UIModalPresentationOverFullScreen;
        self.modalTransitionStyle = UIModalTransitionStyleCrossDissolve;
    }
    return self;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    UIControl* around = [UIControl new];
    around.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
    around.accessibilityLabel = @"Back to the game";
    [around addTarget:self action:@selector(close) forControlEvents:UIControlEventTouchUpInside];
    UIView* panel = [UIView new];
    panel.backgroundColor = [VIaTheme.background colorWithAlphaComponent:0.96];
    panel.layer.borderWidth = 1;
    panel.layer.borderColor = VIaTheme.stroke.CGColor;
    UIScrollView* scroll = [UIScrollView new];
    scroll.showsVerticalScrollIndicator = NO;
    _rows = [UIStackView new];
    _rows.axis = UILayoutConstraintAxisVertical;
    _rows.spacing = 6;
    [self.view addSubview:around];
    [self.view addSubview:panel];
    [panel addSubview:scroll];
    [scroll addSubview:_rows];
    for (UIView* v in @[ around, panel, scroll, _rows ]) v.translatesAutoresizingMaskIntoConstraints = NO;
    UIView* all = self.view;
    UILayoutGuide* safe = all.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [around.topAnchor constraintEqualToAnchor:all.topAnchor],
        [around.bottomAnchor constraintEqualToAnchor:all.bottomAnchor],
        [around.leadingAnchor constraintEqualToAnchor:all.leadingAnchor],
        [around.trailingAnchor constraintEqualToAnchor:all.trailingAnchor],
        [panel.topAnchor constraintEqualToAnchor:all.topAnchor],
        [panel.bottomAnchor constraintEqualToAnchor:all.bottomAnchor],
        [panel.trailingAnchor constraintEqualToAnchor:all.trailingAnchor],
        [panel.leadingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-380],
        [scroll.topAnchor constraintEqualToAnchor:panel.topAnchor],
        [scroll.bottomAnchor constraintEqualToAnchor:panel.bottomAnchor],
        [scroll.leadingAnchor constraintEqualToAnchor:panel.leadingAnchor constant:22],
        [scroll.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-16],
        [_rows.topAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.topAnchor constant:22],
        [_rows.bottomAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.bottomAnchor constant:-22],
        [_rows.leadingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.leadingAnchor],
        [_rows.trailingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.trailingAnchor],
        [_rows.widthAnchor constraintEqualToAnchor:scroll.frameLayoutGuide.widthAnchor],
    ]];
    [self fill];
}

- (void)fill {
    __weak VIaGameMenu* weak = self;
    [_rows addArrangedSubview:[VIaButton buttonWithTitle:@"Back to the game" symbol:@"play.fill" style:VIaButtonStylePrimary tapped:^(UIView*) { [weak close]; }]];
    for (const via::app::Option& o : via::app::options())
        if (o.live && o.group != "Graphics") [_rows addArrangedSubview:VIaOptionRow(o, NO)];
    [_rows addArrangedSubview:VIaOptionRow(via::app::option("graphics"), NO)];
    [_rows addArrangedSubview:[VIaRows row:@"Size and place of the buttons" detail:nil end:[VIaRows button:@"Edit" tapped:^(UIView*) {
        if (!weak) return;
        [VIaPadEditorViewController editOver:weak done:^(VIaPadEditorViewController* editor) { editor.closed = weak.controlsChanged; }];
    }]]];
    [_rows addArrangedSubview:[VIaRows toggle:@"On-screen buttons" on:VIaSettings.shared.touchControlsEnabled changed:^(BOOL on) {
        VIaSettings.shared.touchControlsEnabled = on;
        if (weak.controlsChanged) weak.controlsChanged();
    }]];
    if ([VIaDeveloperMode isDeveloperBuild]) {
        UILabel* title = [UILabel new];
        title.attributedText = [VIaTheme heading:@"Programming menu" size:16 color:VIaTheme.accentA];
        [_rows addArrangedSubview:[VIaRows separator]];
        [_rows addArrangedSubview:title];
        [_rows addArrangedSubview:VIaProgrammingMenuChoice(NO)];
        [_rows addArrangedSubview:[VIaButton buttonWithTitle:@"Open the code" symbol:@"chevron.left.forwardslash.chevron.right" style:VIaButtonStyleSecondary tapped:^(UIView*) {
            [weak dismissViewControllerAnimated:YES completion:^{ [VIaCodeScreens openList:nil]; }];
        }]];
    }
    [_rows addArrangedSubview:[VIaRows separator]];
    if (_gameRuns)
        [_rows addArrangedSubview:[VIaRows caption:@"To end the game, save in it and close the app."]];
    else
        [_rows addArrangedSubview:[VIaButton buttonWithTitle:@"Close the game screen" symbol:@"xmark" style:VIaButtonStyleDestructive tapped:^(UIView*) {
            void (^leave)(void) = weak.leave;
            [weak dismissViewControllerAnimated:YES completion:leave];
        }]];
}

- (void)close { [self dismissViewControllerAnimated:YES completion:nil]; }

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)prefersStatusBarHidden { return YES; }
- (BOOL)prefersHomeIndicatorAutoHidden { return YES; }

@end
