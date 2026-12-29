#pragma once

// The folders of saved games, one for each profile: the engine reads and writes the one in use, so every profile keeps its own progress.
// Main queue only.

#import <UIKit/UIKit.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaSavesDidChange;

@interface VIaSaveProfile : NSObject
@property(nonatomic, readonly) NSString* name;    // "My saves", "Profile 2"
@property(nonatomic, readonly) NSString* folder;  // its path
@property(nonatomic, readonly) NSUInteger files;
@property(nonatomic, readonly) uint64_t bytes;
@property(nonatomic, readonly, nullable) NSDate* last;  // the newest of them
@end

@interface VIaSaves : NSObject
+ (NSArray<VIaSaveProfile*>*)profiles;  // "My saves" first, which is always there
+ (VIaSaveProfile*)inUse;
+ (void)use:(VIaSaveProfile*)profile;
+ (void)add;                                                          // an empty one, in use from now on
+ (void)remove:(VIaSaveProfile*)profile from:(UIViewController*)page;  // asks first
+ (void)share:(VIaSaveProfile*)profile from:(UIViewController*)page;   // as a ZIP
+ (void)bringFrom:(UIViewController*)page;                             // a folder of saves, copied into a new profile
@end

NS_ASSUME_NONNULL_END
