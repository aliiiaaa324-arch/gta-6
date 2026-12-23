#import "AppDelegate.h"

#import "JitBridge.h"
#import "UI/Console.h"
#import "UI/ConsoleFeed.h"
#import "UI/DeveloperMode.h"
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
    return YES;
}
@end
