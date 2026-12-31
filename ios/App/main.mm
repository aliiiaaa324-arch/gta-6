#import <UIKit/UIKit.h>

#import "AppDelegate.h"
#import "UI/MetalHud.h"

int main(int argc, char* argv[]) {
    @autoreleasepool {
        [VIaMetalHud prepare];
        return UIApplicationMain(argc, argv, nil, NSStringFromClass([VIaAppDelegate class]));
    }
}
