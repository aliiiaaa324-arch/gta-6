#pragma once

// The app's own log: shown on the details page, and in the developer build also in the console (Console.h).

#import <Foundation/Foundation.h>

#include "LogLines.h"

NS_ASSUME_NONNULL_BEGIN

extern NSNotificationName const VIaLogDidChange;

@interface VIaLog : NSObject
+ (void)add:(NSString*)format, ... NS_FORMAT_FUNCTION(1, 2);    // what the app did
+ (void)warn:(NSString*)format, ... NS_FORMAT_FUNCTION(1, 2);   // something is missing, was ignored or was stopped; the app goes on
+ (void)error:(NSString*)format, ... NS_FORMAT_FUNCTION(1, 2);  // something did not work
+ (NSString*)text;                                              // this app's newest lines
@end

// Holds the lines above, and in the developer build everything ConsoleFeed.h collects as well. Any thread may add.
via::app::LogStore& VIaLogStore();
int64_t VIaLogNow();  // Unix time in milliseconds

NS_ASSUME_NONNULL_END
