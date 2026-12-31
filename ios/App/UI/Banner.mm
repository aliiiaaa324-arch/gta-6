#import "Banner.h"

#import "Theme.h"

void VIaBanner(NSString* text, UIWindow* window, NSTimeInterval seconds) {
    if (!window) return;
    UILabel* label = [UILabel new];
    label.text = text;
    label.textColor = VIaTheme.textPrimary;
    label.font = [VIaTheme font:14 weight:UIFontWeightSemibold];
    label.textAlignment = NSTextAlignmentCenter;
    label.numberOfLines = 0;
    UIView* pill = [UIView new];
    pill.userInteractionEnabled = NO;
    pill.backgroundColor = VIaTheme.cardRaised;
    pill.layer.cornerRadius = 18;
    pill.layer.borderWidth = 1;
    pill.layer.borderColor = VIaTheme.stroke.CGColor;
    pill.translatesAutoresizingMaskIntoConstraints = NO;
    label.translatesAutoresizingMaskIntoConstraints = NO;
    [pill addSubview:label];
    [window addSubview:pill];
    [NSLayoutConstraint activateConstraints:@[
        [label.topAnchor constraintEqualToAnchor:pill.topAnchor constant:10],
        [label.bottomAnchor constraintEqualToAnchor:pill.bottomAnchor constant:-10],
        [label.leadingAnchor constraintEqualToAnchor:pill.leadingAnchor constant:20],
        [label.trailingAnchor constraintEqualToAnchor:pill.trailingAnchor constant:-20],
        [pill.centerXAnchor constraintEqualToAnchor:window.centerXAnchor],
        [pill.widthAnchor constraintLessThanOrEqualToAnchor:window.widthAnchor constant:-40],
        [pill.bottomAnchor constraintEqualToAnchor:window.safeAreaLayoutGuide.bottomAnchor constant:-96],
    ]];
    pill.alpha = 0;
    [UIView animateWithDuration:0.2 animations:^{ pill.alpha = 1; }];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [UIView animateWithDuration:0.3 animations:^{ pill.alpha = 0; } completion:^(BOOL) { [pill removeFromSuperview]; }];
    });
}
