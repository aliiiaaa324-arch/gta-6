#import "LogBuffer.h"

NSNotificationName const VIaLogDidChange = @"VIaLogDidChange";

static NSMutableArray<NSString*>* gLines;
static dispatch_queue_t gQueue;

@implementation VIaLog
+ (void)initialize {
    if (self != VIaLog.class) return;
    gLines = [NSMutableArray new];
    gQueue = dispatch_queue_create("portbeta.log", DISPATCH_QUEUE_SERIAL);
}
+ (void)add:(NSString*)format, ... {
    va_list args;
    va_start(args, format);
    NSString* msg = [[NSString alloc] initWithFormat:format arguments:args];
    va_end(args);
    static NSDateFormatter* f;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        f = [NSDateFormatter new];
        f.dateFormat = @"HH:mm:ss";
    });
    NSString* line = [NSString stringWithFormat:@"%@  %@", [f stringFromDate:NSDate.date], msg];
    NSLog(@"[portbeta] %@", msg);
    dispatch_sync(gQueue, ^{
        [gLines addObject:line];
        if (gLines.count > 400) [gLines removeObjectsInRange:NSMakeRange(0, gLines.count - 400)];
    });
    dispatch_async(dispatch_get_main_queue(), ^{ [NSNotificationCenter.defaultCenter postNotificationName:VIaLogDidChange object:nil]; });
}
+ (NSString*)text {
    __block NSString* t;
    dispatch_sync(gQueue, ^{ t = [gLines componentsJoinedByString:@"\n"]; });
    return t;
}
@end
