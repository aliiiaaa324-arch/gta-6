#import "ConsoleFeed.h"

#import <OSLog/OSLog.h>
#import <UIKit/UIKit.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <memory>

#include "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "LogBuffer.h"
#include "RunLog.h"
#import "Theme.h"

using namespace via::app;

namespace {

constexpr off_t kSessionLogCap = 16 << 20;
constexpr size_t kReadPerTick = 512 << 10;

NSString* gDir;  // <Caches>/PortBeta/console

NSString* File(NSString* name) { return [gDir stringByAppendingPathComponent:name]; }

// A line of the process's output. The app's own lines come through here too (NSLog writes to stderr) and are in the store already.
void AddPrinted(const std::string& line) {
    const std::string_view text = without_nslog_prefix(line);
    if (text.find("[portbeta] ") != std::string_view::npos) return;
    const LogSource source = text.size() == line.size() ? LogSource::Engine : LogSource::System;
    VIaLogStore().add(source, source == LogSource::System ? std::min(classify_line(text), LogLevel::Warning) : classify_line(text), text, VIaLogNow());
}

// The last errors of a log an earlier launch left.
void AddLastErrors(const std::string& log, NSString* from) {
    std::vector<std::string> errors;
    LineSplitter splitter;
    const auto keep = [&](const std::string& line) {
        const std::string_view text = without_nslog_prefix(line);
        if (classify_line(text) == LogLevel::Error || text.find("[portbeta] ERROR") != std::string_view::npos) errors.emplace_back(text);
    };
    splitter.feed(log, keep);
    splitter.flush(keep);
    const size_t first = errors.size() > 60 ? errors.size() - 60 : 0;  // a crash alone prints some twenty
    for (size_t i = first; i < errors.size(); ++i) [VIaLog error:@"%@: %@", from, @(errors[i].c_str()) ?: @""];
}

void ReportLastLaunch() {
    // The file is there while the app is open, and gone once it is in the background or was closed.
    if ([NSFileManager.defaultManager fileExistsAtPath:File(@"open")]) {
        [VIaLog error:@"The app ended last time while it was open: a crash, or iOS or a debugger ended it"];
        FileTail tail(File(@"session.log").fileSystemRepresentation, false);
        std::string log;
        tail.read(static_cast<size_t>(kSessionLogCap) * 2, &log);
        AddLastErrors(log, @"last launch");
    }
    const std::string dir = [VIaEngineBridge runLogDirectory].fileSystemRepresentation;
    const RunLogState run = run_log_state(dir, static_cast<uint32_t>(getpid()));
    if (run.kind != RunLogState::Kind::EndedTheApp) return;
    [VIaLog error:@"Last engine run: %@", @(run_log_summary(run).c_str())];
    AddLastErrors(run_log_read_tail(dir, 256 << 10), @"last engine run");
}

// Sends stdout and stderr to a new session log; on a phone they lead nowhere.
void CaptureOutput() {
    const std::string path = File(@"session.log").fileSystemRepresentation;
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0 || ::dup2(fd, 1) < 0 || ::dup2(fd, 2) < 0) [VIaLog warn:@"The console cannot read the app's output: %@", @(std::strerror(errno))];
    if (fd > 2) ::close(fd);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
}

void FollowOutput() {
    static dispatch_source_t timer;
    static FileTail session(File(@"session.log").fileSystemRepresentation, false);
    static FileTail engine(run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation), true);
    static LineSplitter sessionLines, engineLines;
    dispatch_queue_t queue = dispatch_queue_create("portbeta.console.output", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
    dispatch_source_set_timer(timer, DISPATCH_TIME_NOW, NSEC_PER_SEC / 4, NSEC_PER_SEC / 20);
    dispatch_source_set_event_handler(timer, ^{
        @autoreleasepool {
            std::string bytes;
            if (session.read(kReadPerTick, &bytes)) sessionLines.feed(bytes, AddPrinted);
            bytes.clear();
            if (engine.read(kReadPerTick, &bytes)) engineLines.feed(bytes, AddPrinted);
            struct stat st;
            const char* path = File(@"session.log").fileSystemRepresentation;
            if (::stat(path, &st) == 0 && st.st_size > kSessionLogCap) ::truncate(path, 0);  // written with O_APPEND: goes on at the start
        }
    });
    dispatch_resume(timer);
}

// Reads iOS's log of this process, then again after a pause that keeps this under about 3 % of one core.
void FollowSystemLog(dispatch_queue_t queue, NSDate* seen) {
    dispatch_async(queue, ^{
        const CFTimeInterval begin = CACurrentMediaTime();
        NSDate* newest = seen;
        @autoreleasepool {
            NSError* error = nil;
            OSLogStore* store = [OSLogStore storeWithScope:OSLogStoreCurrentProcessIdentifier error:&error];
            OSLogEnumerator* entries = [store entriesEnumeratorWithOptions:0 position:seen ? [store positionWithDate:seen] : nil predicate:nil error:&error];
            if (!entries) {
                [VIaLog warn:@"iOS does not let the app read its system log: %@", error.localizedDescription ?: @"no reason given"];
                return;
            }
            for (OSLogEntry* entry in entries) {
                if (seen && [entry.date compare:seen] != NSOrderedDescending) continue;
                newest = entry.date;
                if (![entry isKindOfClass:OSLogEntryLog.class]) continue;
                OSLogEntryLog* log = (OSLogEntryLog*)entry;
                if (log.level != OSLogEntryLogLevelError && log.level != OSLogEntryLogLevelFault) continue;
                NSString* from = log.subsystem.length ? log.subsystem : log.sender;
                const std::string text = std_of([NSString stringWithFormat:@"%@: %@", from, log.composedMessage]);
                VIaLogStore().add(LogSource::System, classify_system(text), text, static_cast<int64_t>(entry.date.timeIntervalSince1970 * 1000));
            }
        }
        const double pause = std::max(2.0, 30 * (CACurrentMediaTime() - begin));
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(pause * NSEC_PER_SEC)), queue, ^{ FollowSystemLog(queue, newest); });
    });
}

NSUncaughtExceptionHandler* gNextHandler;

void OnUncaughtException(NSException* e) {
    // To stderr, which is the session log: the next launch shows it.
    std::fprintf(stderr, "uncaught exception %s: %s\n", e.name.UTF8String ?: "", e.reason.UTF8String ?: "");
    for (NSString* frame in e.callStackSymbols) std::fprintf(stderr, "  %s\n", frame.UTF8String ?: "");
    if (gNextHandler) gNextHandler(e);
}

void MarkOpen(BOOL open) {
    if (open) [NSFileManager.defaultManager createFileAtPath:File(@"open") contents:nil attributes:nil];
    else [NSFileManager.defaultManager removeItemAtPath:File(@"open") error:nil];
}

void Observe() {
    NSNotificationCenter* nc = NSNotificationCenter.defaultCenter;
    const auto on = ^(NSNotificationName name, void (^what)(void)) {
        [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification*) { what(); }];
    };
    on(UIApplicationWillEnterForegroundNotification, ^{ MarkOpen(YES); });
    on(UIApplicationDidEnterBackgroundNotification, ^{ MarkOpen(NO); });
    on(UIApplicationWillTerminateNotification, ^{ MarkOpen(NO); });
    on(UIApplicationDidReceiveMemoryWarningNotification, ^{
        [VIaLog warn:@"iOS warns that memory is low: this app holds %@ and may allocate %@ more", [VIaTheme formatBytes:[VIaDeviceInfo residentMemory]],
                     [VIaTheme formatBytes:[VIaDeviceInfo availableMemory]]];
    });
    (void)[VIaDeviceInfo thermalLevel];  // iOS reports changes only once the state has been read
    on(NSProcessInfoThermalStateDidChangeNotification, ^{
        NSString* state = [VIaDeviceInfo thermalStateName];
        if ([VIaDeviceInfo thermalLevel] >= 2) [VIaLog warn:@"The phone is hot (thermal state %@): iOS slows it down", state];
        else [VIaLog add:@"Thermal state: %@", state];
    });
    on(NSProcessInfoPowerStateDidChangeNotification, ^{
        if ([VIaDeviceInfo lowPowerMode]) [VIaLog warn:@"Low Power Mode is on: iOS slows the phone down"];
        else [VIaLog add:@"Low Power Mode is off"];
    });
}

}  // namespace

@implementation VIaConsoleFeed
+ (void)start {
    gDir = [[VIaEngineBridge selfTestStateDir] stringByAppendingPathComponent:@"console"];
    NSError* error = nil;
    if (![NSFileManager.defaultManager createDirectoryAtPath:gDir withIntermediateDirectories:YES attributes:nil error:&error])
        [VIaLog warn:@"The console has no folder for its files: %@", error.localizedDescription];
    ReportLastLaunch();
    CaptureOutput();
    MarkOpen(YES);
    gNextHandler = NSGetUncaughtExceptionHandler();
    NSSetUncaughtExceptionHandler(OnUncaughtException);
    FollowOutput();
    FollowSystemLog(dispatch_queue_create("portbeta.console.system", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0)), nil);
    Observe();
}
@end
