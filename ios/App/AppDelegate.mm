#import "AppDelegate.h"

#import "LauncherViewController.h"

@implementation VIaAppDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [VIaLauncherViewController new];
    [self.window makeKeyAndVisible];
    application.idleTimerDisabled = YES;  // the screen stays on while a title runs
    return YES;
}
@end
