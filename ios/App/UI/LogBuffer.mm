#import "LogBuffer.h"

NSNotificationName const VIaLogDidChange = @"VIaLogDidChange";

via::app::LogStore& VIaLogStore() {
    static auto* store = new via::app::LogStore;  // never destroyed: threads log until the process ends
    return *store;
}

int64_t VIaLogNow() { return static_cast<int64_t>(NSDate.date.timeIntervalSince1970 * 1000); }

static void Add(via::app::LogLevel level, NSString* format, va_list args) {
    NSString* msg = [[NSString alloc] initWithFormat:format arguments:args];
    NSString* tag = level == via::app::LogLevel::Info ? @"" : [@(via::app::log_level_name(level)) stringByAppendingString:@": "];
    NSLog(@"[portbeta] %@%@", tag, msg);
    VIaLogStore().add(via::app::LogSource::App, level, msg.UTF8String ?: "", VIaLogNow());
    dispatch_async(dispatch_get_main_queue(), ^{ [NSNotificationCenter.defaultCenter postNotificationName:VIaLogDidChange object:nil]; });
}

@implementation VIaLog
+ (void)add:(NSString*)format, ... {
    va_list args;
    va_start(args, format);
    Add(via::app::LogLevel::Info, format, args);
    va_end(args);
}
+ (void)warn:(NSString*)format, ... {
    va_list args;
    va_start(args, format);
    Add(via::app::LogLevel::Warning, format, args);
    va_end(args);
}
+ (void)error:(NSString*)format, ... {
    va_list args;
    va_start(args, format);
    Add(via::app::LogLevel::Error, format, args);
    va_end(args);
}
+ (NSString*)text {
    const via::app::LogSource app = via::app::LogSource::App;
    return @(via::app::format_entries(VIaLogStore().newest(via::app::LogLevel::Info, 400, &app)).c_str()) ?: @"";
}
@end
