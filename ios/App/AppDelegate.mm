#import "AppDelegate.h"

#import "JitBridge.h"
#import "UI/Console.h"
#import "UI/ConsoleFeed.h"
#import "UI/DeveloperMode.h"
#import "UI/ArchiveImport.h"
#import "UI/Game.h"
#import "Reports.h"
#import "RootViewController.h"
#import "Settings.h"

// The app has one window, in the one scene that Info.plist names.
@interface VIaSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow* window;
@end

@implementation VIaSceneDelegate
- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options {
    self.window = [[([VIaDeveloperMode isDeveloperBuild] ? VIaConsoleWindow.class : UIWindow.class) alloc] initWithWindowScene:(UIWindowScene*)scene];
    self.window.rootViewController = [VIaRootViewController new];
    self.window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
    [self.window makeKeyAndVisible];
    [VIaSettings.shared learnFromLastRun];
    [VIaReports startOver:self.window.rootViewController];
    [self scene:scene openURLContexts:options.URLContexts];
}
// Share, then Leonida, in the Files app.
- (void)scene:(UIScene*)scene openURLContexts:(NSSet<UIOpenURLContext*>*)contexts {
    NSMutableArray<NSURL*>* files = [NSMutableArray new];
    for (UIOpenURLContext* c in contexts)
        if (c.URL.isFileURL) [files addObject:c.URL];
    if (files.count) [VIaGame.shared takeHanded:files from:self.window.rootViewController];
}
@end

@implementation VIaAppDelegate
- (BOOL)application:(UIApplication*)application didFinishLaunchingWithOptions:(NSDictionary*)launchOptions {
    if ([VIaDeveloperMode isDeveloperBuild]) [VIaConsoleFeed start];  // before everything else, so that it misses nothing
    [VIaJit startup];  // early: it finds out whether the last launch ended inside the first run of the prepared JIT pages
    [VIaArchiveImporter gamesRootPath];  // the Files app shows no folder of an app that is empty, and games are moved into it there
    return YES;
}
// The app is made for landscape. The code editor may stand upright too, which Info.plist leaves out so that the app starts in landscape.
- (UIInterfaceOrientationMask)application:(UIApplication*)application supportedInterfaceOrientationsForWindow:(UIWindow*)window {
    return UIInterfaceOrientationMaskAllButUpsideDown;
}
@end
