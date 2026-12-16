#import "EngineBridge.h"

#import "UI/Settings.h"

#include <sys/types.h>
#include <unistd.h>

// Not in the public SDK headers; the same call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);
static const unsigned int kCsOpsStatus = 0;
static const uint32_t kCsDebugged = 0x10000000;

@implementation VIaEngineBridge

+ (VIaEngineState)state {
    return gta6rt_host_ios_main != nullptr ? VIaEngineStateLinked : VIaEngineStateNotLinked;
}

+ (BOOL)jitAvailable {
    uint32_t flags = 0;
    if (csops(getpid(), kCsOpsStatus, &flags, sizeof flags) != 0) return NO;
    return (flags & kCsDebugged) != 0;
}

+ (void)launchWithPackageDir:(NSString*)packageDir
                  executable:(NSString*)exe
                  metalLayer:(void*)layer
                  completion:(void (^)(NSString* error))completion {
    if ([self state] == VIaEngineStateNotLinked) {
        completion(@"The engine is not part of this build yet: gta6rt_host_ios_main is missing (the host has not been "
                   @"ported to iOS). Nothing was started.");
        return;
    }
    if (![self jitAvailable]) {
        completion(@"JIT is not enabled for this process. Start the app through a JIT-enabling tool (a debugger must be "
                   @"attached) and try again.");
        return;
    }
    // The engine reads its tunables from the environment (PORTBETA_TARGET_FPS, PORTBETA_RENDER_SCALE, PORTBETA_HUD).
    [[VIaSettings shared].engineEnvironment enumerateKeysAndObjectsUsingBlock:^(NSString* k, NSString* v, BOOL*) {
        setenv(k.UTF8String, v.UTF8String, 1);
    }];
    NSString* pkg = [packageDir copy];
    NSString* path = [exe copy];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const int rc = gta6rt_host_ios_main(pkg.fileSystemRepresentation, path.fileSystemRepresentation, layer);
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(rc == 0 ? nil : [NSString stringWithFormat:@"The engine stopped with status %d.", rc]);
        });
    });
}

@end
