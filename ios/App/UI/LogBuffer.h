#pragma once

// A small in-app log (newest last) shown on the Device tab and shareable from there.

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaLogDidChange;

@interface VIaLog : NSObject
+ (void)add:(NSString*)format, ... NS_FORMAT_FUNCTION(1, 2);
+ (NSString*)text;
@end

NS_ASSUME_NONNULL_END
