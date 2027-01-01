#import "PickerFix.h"

#import <dlfcn.h>
#import <objc/runtime.h>

#import "DeviceInfo.h"
#import "LogBuffer.h"

static IMP g_setHost;
static NSString* g_signedAs;

static void SetHost(id self, SEL name, NSString*) { reinterpret_cast<void (*)(id, SEL, NSString*)>(g_setHost)(self, name, g_signedAs); }

void VIaFixFilePicker(void) {
    static bool looked;
    if (looked) return;
    looked = true;
    NSString* const bundle = NSBundle.mainBundle.bundleIdentifier;
    NSString* const signedAs = [VIaDeviceInfo signedIdentifier];
    if (!signedAs.length || [signedAs isEqualToString:bundle]) return;
    for (const char* path : {"/System/Library/Frameworks/DocumentManager.framework/DocumentManager", "/System/Library/PrivateFrameworks/DocumentManager.framework/DocumentManager"})
        if (dlopen(path, RTLD_LAZY)) break;
    Class const configuration = NSClassFromString(@"DOCConfiguration");
    Method const method = configuration ? class_getInstanceMethod(configuration, NSSelectorFromString(@"setHostIdentifier:")) : nil;
    if (!method) {
        [VIaLog warn:@"File window: the app is signed as %@ and called %@, and this iOS has no place to say so; its Open button may not answer", signedAs, bundle];
        return;
    }
    g_signedAs = [signedAs copy];
    g_setHost = method_getImplementation(method);
    method_setImplementation(method, reinterpret_cast<IMP>(SetHost));
    [VIaLog add:@"File window: the app is signed as %@ and called %@; the window is told the first", signedAs, bundle];
}
