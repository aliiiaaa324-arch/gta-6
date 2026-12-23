#pragma once

// Collects what the developer console shows (Console.h), from the first moment of the launch. Developer build only.
//
//   the app            VIaLog (LogBuffer.h) puts its lines in the store itself
//   the engine         everything the process writes to stdout and stderr: both go to a file from here on, and during a run to the
//                      engine log (RunLog.h); the feed reads what is added to either
//   iOS                errors and faults Apple's frameworks log about this process (OSLogStore)
//   the last launch    whether the app ended while it was open, and the last errors it printed
//   warnings of iOS    memory and heat

#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface VIaConsoleFeed : NSObject
+ (void)start;  // once, first thing in the launch, on the main thread
@end

NS_ASSUME_NONNULL_END
