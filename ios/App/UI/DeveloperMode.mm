#import "DeveloperMode.h"

#import "Theme.h"

#include <cmath>
#include <string>

#include "DevCode.h"
#include "DevCode.inc"  // kDevCodeRounds, kDevCodeSalt, kDevCodeHash: tools/ios/make_developer_code.py

NSNotificationName const VIaDeveloperModeDidChange = @"VIaDeveloperModeDidChange";

static NSString* const kDeveloperKey = @"via.developerOptions";
static const NSInteger kTapsNeeded = 7;
static const CFTimeInterval kTapWindow = 1.5;  // seconds allowed between two taps of the seven
static NSString* const kFailuresKey = @"via.developerCodeFailures";      // wrong tries since the last right code
static NSString* const kLockedUntilKey = @"via.developerCodeLockedUntil";  // NSDate before which the app does not ask again

static via::app::devcode::Stored StoredCode() {
    via::app::devcode::Stored s;
    for (size_t i = 0; i < s.salt.size(); ++i) s.salt[i] = kDevCodeSalt[i];
    for (size_t i = 0; i < s.hash.size(); ++i) s.hash[i] = kDevCodeHash[i];
    s.rounds = kDevCodeRounds;
    return s;
}

// A pill with the text near the bottom of the window, gone after two seconds.
static void Banner(NSString* text, UIWindow* window) {
    if (!window) return;
    UILabel* label = [UILabel new];
    label.text = text;
    label.textColor = VIaTheme.textPrimary;
    label.font = [VIaTheme font:14 weight:UIFontWeightSemibold];
    label.textAlignment = NSTextAlignmentCenter;
    label.numberOfLines = 0;
    UIView* pill = [UIView new];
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
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(2.5 * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        [UIView animateWithDuration:0.3 animations:^{ pill.alpha = 0; } completion:^(BOOL) { [pill removeFromSuperview]; }];
    });
}

static BOOL gAsking = NO;  // the question is on screen, or a code is being checked: one at a time

@interface VIaDeveloperTapTarget : NSObject
@property(nonatomic) NSInteger taps;
@property(nonatomic) CFTimeInterval last;
- (void)tapped:(UITapGestureRecognizer*)recognizer;
@end

@implementation VIaDeveloperMode

+ (BOOL)isDeveloperBuild {
    static BOOL developer;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        // A property list <true/> loads as an NSNumber; a string such as "YES" is not the key's meaning and counts as the normal build.
        id value = [NSBundle.mainBundle objectForInfoDictionaryKey:@"VIADeveloperBuild"];
        developer = [value isKindOfClass:NSNumber.class] && [(NSNumber*)value boolValue];
    });
    return developer;
}

+ (BOOL)enabled {
    if (![self isDeveloperBuild]) return NO;  // the normal build has no developer options, whatever the settings or launch arguments say
#if TARGET_OS_SIMULATOR
    // The screenshot run turns the options on for one launch with -via-developer 1: a launch argument lives in the argument domain
    // of the defaults, so nothing is written and the next launch is a player's again.
    if ([NSUserDefaults.standardUserDefaults boolForKey:@"via-developer"]) return YES;
#endif
    return [NSUserDefaults.standardUserDefaults boolForKey:kDeveloperKey];
}

+ (void)setEnabled:(BOOL)on {
    if (![self isDeveloperBuild] || on == [self enabled]) return;
    [NSUserDefaults.standardUserDefaults setBool:on forKey:kDeveloperKey];
    dispatch_async(dispatch_get_main_queue(), ^{
        [NSNotificationCenter.defaultCenter postNotificationName:VIaDeveloperModeDidChange object:nil];
    });
}

+ (void)attachUnlockTo:(UIView*)view {
    if (![self isDeveloperBuild]) return;  // the normal build does not even listen for the taps
    static VIaDeveloperTapTarget* target;  // one counter for every page: the taps are counted wherever they land
    static dispatch_once_t once;
    dispatch_once(&once, ^{ target = [VIaDeveloperTapTarget new]; });
    view.userInteractionEnabled = YES;
    [view addGestureRecognizer:[[UITapGestureRecognizer alloc] initWithTarget:target action:@selector(tapped:)]];
}

+ (void)requestUnlockInWindow:(UIWindow*)window {
    if (![self isDeveloperBuild] || !window || gAsking) return;
    NSUserDefaults* defaults = NSUserDefaults.standardUserDefaults;
    NSDate* until = [defaults objectForKey:kLockedUntilKey];
    const NSTimeInterval left = until ? [until timeIntervalSinceNow] : 0;
    if (left > 0) {
        Banner([NSString stringWithFormat:@"Too many wrong codes. Try again in %.0f s.", std::ceil(left)], window);
        return;
    }
    UIViewController* top = window.rootViewController;
    while (top.presentedViewController) top = top.presentedViewController;
    if (!top) return;
    UIAlertController* alert = [UIAlertController alertControllerWithTitle:@"Developer code"
                                                                   message:@"Enter the code to turn on developer options."
                                                            preferredStyle:UIAlertControllerStyleAlert];
    [alert addTextFieldWithConfigurationHandler:^(UITextField* field) {
        field.secureTextEntry = YES;
        field.placeholder = @"Code";
        field.autocapitalizationType = UITextAutocapitalizationTypeAllCharacters;
        field.autocorrectionType = UITextAutocorrectionTypeNo;
        field.spellCheckingType = UITextSpellCheckingTypeNo;
        field.keyboardType = UIKeyboardTypeASCIICapable;
        field.accessibilityIdentifier = @"developer-code";
    }];
    __weak UIAlertController* weakAlert = alert;
    [alert addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { gAsking = NO; }]];
    [alert addAction:[UIAlertAction actionWithTitle:@"Unlock" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        NSString* typed = weakAlert.textFields.firstObject.text ?: @"";
        const std::string code(typed.UTF8String ?: "");
        if (code.empty()) {  // nothing typed is not a wrong code
            gAsking = NO;
            return;
        }
        // A guess costs a few hundred thousand hash rounds (about half a second): not on the main queue.
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            const bool ok = via::app::devcode::matches(code, StoredCode());
            dispatch_async(dispatch_get_main_queue(), ^{
                gAsking = NO;
                if (ok) {
                    [defaults removeObjectForKey:kFailuresKey];
                    [defaults removeObjectForKey:kLockedUntilKey];
                    [VIaDeveloperMode setEnabled:YES];
                    Banner(@"Developer options on. The internal tests are on the Code page.", window);
                    return;
                }
                const NSInteger failures = [defaults integerForKey:kFailuresKey] + 1;
                [defaults setInteger:failures forKey:kFailuresKey];
                const double wait = via::app::devcode::wait_after_failures((int)failures);
                if (wait > 0) [defaults setObject:[NSDate dateWithTimeIntervalSinceNow:wait] forKey:kLockedUntilKey];
                Banner(wait > 0 ? [NSString stringWithFormat:@"Wrong code. The next try is possible in %.0f s.", wait] : @"Wrong code.", window);
            });
        });
    }]];
    gAsking = YES;
    [top presentViewController:alert animated:YES completion:nil];
}

@end

@implementation VIaDeveloperTapTarget

- (void)tapped:(UITapGestureRecognizer*)recognizer {
    const CFTimeInterval now = CACurrentMediaTime();
    self.taps = (now - self.last <= kTapWindow) ? self.taps + 1 : 1;
    self.last = now;
    if (self.taps < kTapsNeeded) return;
    self.taps = 0;
    if ([VIaDeveloperMode enabled]) {  // hiding needs no code
        [VIaDeveloperMode setEnabled:NO];
        Banner(@"Developer options off", recognizer.view.window);
        return;
    }
    [VIaDeveloperMode requestUnlockInWindow:recognizer.view.window];
}

@end
