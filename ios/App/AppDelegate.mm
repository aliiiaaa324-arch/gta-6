#import "AppDelegate.h"

#import "JitBridge.h"
#import "RootViewController.h"
#import "Settings.h"

@implementation VIaAppDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    [VIaJit startup];  // first: it finds out whether the last launch ended inside the first run of the prepared JIT pages
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [VIaRootViewController new];
    self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [self.window makeKeyAndVisible];
    return YES;
}
@end
