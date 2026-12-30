#import "AppDelegate.h"

#import "JitBridge.h"
#import "UI/Console.h"
#import "UI/ConsoleFeed.h"
#import "UI/DeveloperMode.h"
#import "Reports.h"
#import "RootViewController.h"
#import "Settings.h"

@implementation VIaAppDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    const BOOL developer = [VIaDeveloperMode isDeveloperBuild];
    if (developer) [VIaConsoleFeed start];  // before everything else, so that it misses nothing
    [VIaJit startup];  // early: it finds out whether the last launch ended inside the first run of the prepared JIT pages
    self.window = [[(developer ? VIaConsoleWindow.class : UIWindow.class) alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [VIaRootViewController new];
    self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [self.window makeKeyAndVisible];
    [VIaSettings.shared learnFromLastRun];
    [VIaReports startOver:self.window.rootViewController];
    return YES;
}
// The app is made for landscape. The code editor may stand upright too, which Info.plist leaves out so that the app starts in landscape.
- (UIInterfaceOrientationMask)application:(UIApplication*)application supportedInterfaceOrientationsForWindow:(UIWindow*)window {
    return UIInterfaceOrientationMaskAllButUpsideDown;
}
@end
