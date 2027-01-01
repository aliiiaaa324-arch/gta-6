#import "PickerFix.h"

#import <dlfcn.h>
#import <objc/runtime.h>

#import "DeviceInfo.h"
#import "LogBuffer.h"

static IMP g_setHost;
static NSString* g_name;  // what the window is told; nil: what iOS says itself

static void SetHost(id self, SEL name, NSString* host) {
    if (g_name) [VIaLog add:@"File window: %@ instead of %@", g_name, host];
    reinterpret_cast<void (*)(id, SEL, NSString*)>(g_setHost)(self, name, g_name ?: host);
}

static BOOL Hooked(void) {
    if (g_setHost) return YES;
    for (const char* path : {"/System/Library/PrivateFrameworks/DocumentManagerCore.framework/DocumentManagerCore", "/System/Library/PrivateFrameworks/DocumentManager.framework/DocumentManager",
                             "/System/Library/Frameworks/DocumentManager.framework/DocumentManager"})
        dlopen(path, RTLD_LAZY);
    Class const configuration = NSClassFromString(@"DOCConfiguration");
    Method const method = configuration ? class_getInstanceMethod(configuration, NSSelectorFromString(@"setHostIdentifier:")) : nil;
    if (!method) return NO;
    g_setHost = method_getImplementation(method);
    method_setImplementation(method, reinterpret_cast<IMP>(SetHost));
    return YES;
}

// The signature's name when it is not the bundle's. The profile's is the second choice: some tools leave no name to be read.
static NSString* OtherName(void) {
    static NSString* other;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString* const bundle = NSBundle.mainBundle.bundleIdentifier;
        NSString* const signedAs = [VIaDeviceInfo signedIdentifier];
        NSString* const profile = [VIaDeviceInfo profileIdentifier];
        NSString* const name = signedAs.length && ![signedAs hasSuffix:@"*"] ? signedAs : profile.length && ![profile hasSuffix:@"*"] ? profile : signedAs ?: profile;
        if (name.length && [name caseInsensitiveCompare:bundle] != NSOrderedSame) other = [name copy];
        [VIaLog add:@"File window: the bundle is %@, the signature says %@, the profile %@", bundle, signedAs ?: @"nothing", profile ?: @"nothing"];
    });
    return other;
}

static NSString* KeyOf(VIaPicking what) { return what == VIaPickingFolder ? @"via.pickerWayWhole" : @"via.pickerWayFiles"; }
static NSInteger WayOf(VIaPicking what) { return MAX(0, [NSUserDefaults.standardUserDefaults integerForKey:KeyOf(what)]) % 3; }

// The names differ, or nobody can say that they do not.
static BOOL Doubtful(void) {
    if (OtherName()) return YES;
#if TARGET_OS_SIMULATOR
    return NO;
#else
    return ![VIaDeviceInfo signedIdentifier].length;
#endif
}

// Way 1, 2, 3. When the names differ: copies in the signature's name, copies in iOS's own, in place in the signature's name, which is
// what did not help on a phone. Otherwise only the second way copies.
static BOOL Copies(VIaPicking what) {
    const NSInteger way = WayOf(what);
    return Doubtful() ? way < 2 : way == 1;
}

void VIaNextPickerWay(VIaPicking what) { [NSUserDefaults.standardUserDefaults setInteger:(WayOf(what) + 1) % 3 forKey:KeyOf(what)]; }

static NSString* AnswerKeyOf(VIaPicking what) { return [KeyOf(what) stringByAppendingString:@"Answered"]; }
BOOL VIaPickerAnswered(VIaPicking what) { return [NSUserDefaults.standardUserDefaults boolForKey:AnswerKeyOf(what)]; }
void VIaPickerDidAnswer(VIaPicking what) { [NSUserDefaults.standardUserDefaults setBool:YES forKey:AnswerKeyOf(what)]; }

UIDocumentPickerViewController* VIaFilePicker(VIaPicking what, NSArray<UTType*>* types) {
    const NSInteger way = WayOf(what);
    const BOOL copies = Copies(what);
    g_name = way == 1 ? nil : OtherName();
    // A window for folders alone that hands over copies ends the app; one for everything does not.
    UIDocumentPickerViewController* (^const make)(void) = ^{
        UIDocumentPickerViewController* p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:copies ? @[ UTTypeItem, UTTypeFolder ] : types asCopy:copies];
        p.allowsMultipleSelection = copies || what == VIaPickingFiles;
        p.shouldShowFileExtensions = YES;
        return p;
    };
    const BOOL before = Hooked();
    UIDocumentPickerViewController* picker = make();
    if (!before && Hooked()) picker = make();  // its class came with the first one
    [VIaLog add:@"File window: %@, way %ld, %@, %@", what == VIaPickingFolder ? @"a folder" : @"files", (long)way + 1, copies ? @"copies" : @"in place",
                !g_name ? @"iOS's own name" : g_setHost ? [@"as " stringByAppendingString:g_name] : @"no place to tell it the name"];
    return picker;
}
