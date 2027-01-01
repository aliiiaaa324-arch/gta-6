#pragma once

// Facts about this device and process, read from the system (nothing is estimated or made up).

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaDeviceInfo : NSObject
+ (BOOL)isSimulator;
+ (NSString*)modelIdentifier;       // e.g. "iPhone17,2"
+ (NSString*)systemVersion;
+ (NSInteger)cpuCores;
+ (uint64_t)physicalMemory;
+ (uint64_t)availableMemory;        // what this process may still allocate (os_proc_available_memory)
+ (uint64_t)residentMemory;         // this process's resident size
+ (NSString*)thermalStateName;
+ (NSInteger)thermalLevel;          // 0 nominal ... 3 critical
+ (BOOL)lowPowerMode;
+ (uint64_t)freeDiskBytes;          // free space for important usage on the app's volume
+ (void)keepAwake:(BOOL)on for:(NSString*)reason;  // the screen does not lock while there is a reason; main queue
+ (NSString*)screenDescription;     // "1320x2868 @3x, up to 120 Hz"
+ (CGSize)nativePixelSize;

// ---- GPU / Vulkan layer. All values come from Metal or from the driver library itself.
+ (NSString*)metalDeviceName;                    // MTLDevice.name, or @"no Metal device"
+ (uint64_t)gpuAllocatedBytes;                    // MTLDevice.currentAllocatedSize (recommendedMaxWorkingSetSize is macOS-only)
+ (nullable NSString*)bundledVulkanDriverPath;   // libMoltenVK.dylib in the app bundle, if shipped
// dlopen()s the bundled driver and asks it for its instance version and extension count.
// Returns YES when the driver answered; `summary` says what it answered or why not.
+ (BOOL)probeVulkanDriver:(NSString* _Nullable* _Nonnull)summary;

// ---- Signing: two readings of each named entitlement, YES/NO per key (a key is missing when that reading could not be made).
// `signature` is asked of this running process (its code signature, which is what iOS enforces); `profile` is what the embedded
// provisioning profile lists. Both are nil in the Simulator, where an install carries neither.
// The application identifier in the app's signature, without the team before it; nil in the Simulator or when it cannot be read.
+ (nullable NSString*)signedIdentifier;
+ (nullable NSString*)profileIdentifier;  // the one its provisioning profile names
+ (void)readEntitlements:(NSArray<NSString*>*)keys
               signature:(NSDictionary<NSString*, NSNumber*>* _Nullable* _Nonnull)signature
                 profile:(NSDictionary<NSString*, NSNumber*>* _Nullable* _Nonnull)profile;
@end

NS_ASSUME_NONNULL_END
