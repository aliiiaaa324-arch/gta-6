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
+ (NSString*)screenDescription;     // "1320x2868 @3x, up to 120 Hz"
+ (CGSize)nativePixelSize;
@end

NS_ASSUME_NONNULL_END
