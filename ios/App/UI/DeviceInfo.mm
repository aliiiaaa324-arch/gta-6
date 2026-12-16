#import "DeviceInfo.h"

#import <Metal/Metal.h>
#import <UIKit/UIKit.h>
#include <dlfcn.h>
#include <stdint.h>
#import <mach/mach.h>
#import <os/proc.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>

@implementation VIaDeviceInfo
+ (BOOL)isSimulator {
#if TARGET_OS_SIMULATOR
    return YES;
#else
    return NO;
#endif
}
+ (NSString*)modelIdentifier {
#if TARGET_OS_SIMULATOR
    NSString* sim = NSProcessInfo.processInfo.environment[@"SIMULATOR_MODEL_IDENTIFIER"];
    if (sim.length) return [sim stringByAppendingString:@" (simulator)"];
#endif
    struct utsname u;
    uname(&u);
    return [NSString stringWithUTF8String:u.machine];
}
+ (NSString*)systemVersion { return UIDevice.currentDevice.systemVersion; }
+ (NSInteger)cpuCores { return NSProcessInfo.processInfo.activeProcessorCount; }
+ (uint64_t)physicalMemory { return NSProcessInfo.processInfo.physicalMemory; }
+ (uint64_t)availableMemory { return os_proc_available_memory(); }
+ (uint64_t)residentMemory {
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) return 0;
    return info.resident_size;
}
+ (NSInteger)thermalLevel {
    switch (NSProcessInfo.processInfo.thermalState) {
    case NSProcessInfoThermalStateNominal: return 0;
    case NSProcessInfoThermalStateFair: return 1;
    case NSProcessInfoThermalStateSerious: return 2;
    case NSProcessInfoThermalStateCritical: return 3;
    }
    return 0;
}
+ (NSString*)thermalStateName { return @[ @"nominal", @"fair", @"serious", @"critical" ][[self thermalLevel]]; }
+ (BOOL)lowPowerMode { return NSProcessInfo.processInfo.lowPowerModeEnabled; }
+ (uint64_t)freeDiskBytes {
    NSNumber* n = nil;
    [[NSURL fileURLWithPath:NSHomeDirectory()] getResourceValue:&n forKey:NSURLVolumeAvailableCapacityForImportantUsageKey error:nil];
    return n.unsignedLongLongValue;
}
+ (CGSize)nativePixelSize {
    CGRect b = UIScreen.mainScreen.nativeBounds;
    return CGSizeMake(MIN(b.size.width, b.size.height), MAX(b.size.width, b.size.height));
}
+ (NSString*)screenDescription {
    const CGSize px = [self nativePixelSize];
    return [NSString stringWithFormat:@"%.0fx%.0f @%.0fx, up to %ld Hz", px.width, px.height, UIScreen.mainScreen.nativeScale,
                                      (long)UIScreen.mainScreen.maximumFramesPerSecond];
}

+ (NSString*)metalDeviceName {
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    return d ? d.name : @"no Metal device";
}
+ (uint64_t)gpuAllocatedBytes {
    id<MTLDevice> d = MTLCreateSystemDefaultDevice();
    return d ? d.currentAllocatedSize : 0;
}
+ (NSString*)bundledVulkanDriverPath {
    NSString* p = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"libMoltenVK.dylib"];
    return [NSFileManager.defaultManager fileExistsAtPath:p] ? p : nil;
}
+ (BOOL)probeVulkanDriver:(NSString**)summary {
    NSString* path = [self bundledVulkanDriverPath];
    if (!path) {
        *summary = @"libMoltenVK.dylib is not in this build";
        return NO;
    }
    void* lib = dlopen(path.fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char* e = dlerror();
        *summary = [NSString stringWithFormat:@"dlopen failed: %@", e ? ([NSString stringWithUTF8String:e] ?: @"unknown") : @"unknown"];
        return NO;
    }
    typedef void* (*GetProc)(void* instance, const char* name);
    GetProc gipa = (GetProc)dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) {
        *summary = @"driver has no vkGetInstanceProcAddr";
        return NO;
    }
    typedef int32_t (*EnumVersion)(uint32_t*);
    typedef int32_t (*EnumExts)(const char*, uint32_t*, void*);
    EnumVersion ver = (EnumVersion)gipa(NULL, "vkEnumerateInstanceVersion");
    EnumExts exts = (EnumExts)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
    uint32_t v = 0, n = 0;
    if (!ver || ver(&v) != 0 || !exts || exts(NULL, &n, NULL) != 0) {
        *summary = @"driver loaded but would not report its version";
        return NO;
    }
    *summary = [NSString stringWithFormat:@"MoltenVK answers: Vulkan %u.%u.%u, %u instance extensions", v >> 22,
                                          (v >> 12) & 0x3ff, v & 0xfff, n];
    return YES;
}
@end
