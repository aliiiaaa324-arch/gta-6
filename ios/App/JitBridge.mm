#import "JitBridge.h"

#import <UIKit/UIKit.h>

#import "EngineBridge.h"
#import "UI/DeviceInfo.h"
#import "UI/LogBuffer.h"
#import "UI/Tour.h"

#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <string>

// Not in the public SDK headers; the same call every JIT-enabling tool uses to read the code-signing status.
extern "C" int csops(pid_t pid, unsigned int ops, void* useraddr, size_t usersize);

namespace {

constexpr unsigned int kCsOpsStatus = 0;
constexpr uint32_t kCsDebugged = 0x10000000;
constexpr uint32_t kWaitForDebuggerMillis = 5 * 60 * 1000;  // the time to open StikDebug, let it attach, and come back

std::atomic<bool> g_busy{false};

// While the app waits for StikDebug the user leaves it, and an ordinary background app is suspended within seconds. A process that a
// debugger is attached to is not, but between pressing the button and the attach it is an ordinary one. A background task asks iOS for
// a little more running time (about half a minute); the wait thread goes on whenever the app is running again. Main thread only.
UIBackgroundTaskIdentifier g_keep_alive = UIBackgroundTaskInvalid;

void EndKeepAlive() {
    if (g_keep_alive == UIBackgroundTaskInvalid) return;
    const UIBackgroundTaskIdentifier t = g_keep_alive;
    g_keep_alive = UIBackgroundTaskInvalid;
    [UIApplication.sharedApplication endBackgroundTask:t];
}

void BeginKeepAlive() {
    if (g_keep_alive != UIBackgroundTaskInvalid) return;
    g_keep_alive = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"JIT code memory" expirationHandler:^{
        EndKeepAlive();  // the system calls this on the main thread when the time is used up; the task must be ended there
    }];
}

bool FlagDebugged() {
    uint32_t flags = 0;
    if (csops(getpid(), kCsOpsStatus, &flags, sizeof flags) != 0) return false;
    return (flags & kCsDebugged) != 0;
}

bool EngineJitLinked() {
    return gta6rt_ios_jit_acquire != nullptr && gta6rt_ios_jit_status_get != nullptr && gta6rt_ios_jit_set_state_dir != nullptr;
}

via::app::ArenaState ArenaStateOf(int32_t s) {
    switch (s) {
        case GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER: return via::app::ArenaState::WaitingForDebugger;
        case GTA6RT_JIT_STATE_WORKING: return via::app::ArenaState::Working;
        case GTA6RT_JIT_STATE_READY: return via::app::ArenaState::Ready;
        case GTA6RT_JIT_STATE_FAILED: return via::app::ArenaState::Failed;
        default: return via::app::ArenaState::Idle;
    }
}

}  // namespace

@implementation VIaJit

+ (void)startup {
    if (!EngineJitLinked()) return;
    gta6rt_ios_jit_set_state_dir([VIaEngineBridge selfTestStateDir].fileSystemRepresentation);
    gta6rt_ios_jit_status st;
    gta6rt_ios_jit_status_get(&st);
    if (st.previous_probe_killed) [VIaLog error:@"The last launch ended inside the first run of the prepared JIT pages"];
}

+ (via::app::JitFacts)facts {
    using namespace via::app;
    JitFacts f;
    f.engine_linked = [VIaEngineBridge state] == VIaEngineStateLinked && EngineJitLinked();
    f.simulator = [VIaDeviceInfo isSimulator];
    f.machine = std::string([VIaDeviceInfo modelIdentifier].UTF8String ?: "");
    f.os_version = std::string([VIaDeviceInfo systemVersion].UTF8String ?: "");
    f.txm = f.simulator ? Txm::Unknown : classify_txm(f.machine, os_major_of(f.os_version));
    f.debugged = FlagDebugged();
    if (EngineJitLinked()) {
        gta6rt_ios_jit_status st;
        gta6rt_ios_jit_status_get(&st);
        f.attached = st.attached != 0;
        f.arena = ArenaStateOf(st.state);
        f.message = st.message;
        f.arena_bytes = st.arena_bytes;
        f.prepare_millis = st.prepare_millis;
        f.previous_probe_killed = st.previous_probe_killed != 0;
    }
#if TARGET_OS_SIMULATOR
    [VIaTour showJitIn:f];
#endif
    return f;
}

+ (via::app::JitAdvice)advice {
    return via::app::advise([self facts]);
}

+ (BOOL)engineMayStart {
    return via::app::engine_may_start([self facts]);
}

+ (BOOL)busy {
    if (g_busy.load()) return YES;
    if (!EngineJitLinked()) return NO;
    gta6rt_ios_jit_status st;
    gta6rt_ios_jit_status_get(&st);
    return st.state == GTA6RT_JIT_STATE_WAITING_FOR_DEBUGGER || st.state == GTA6RT_JIT_STATE_WORKING;
}

+ (BOOL)stikDebugInstalled {
    NSURL* url = [NSURL URLWithString:@"stikdebug://"];
    return url != nil && [UIApplication.sharedApplication canOpenURL:url];
}

+ (void)prepare:(void (^)(NSString* _Nullable error))completion {
    const via::app::JitFacts f = [self facts];
    if (!f.engine_linked) {
        completion(@"This build has no engine linked in, so there is no code memory to prepare.");
        return;
    }
    if (!f.simulator && f.txm == via::app::Txm::Absent) {
        completion(@"This phone has no TXM: there is nothing to prepare, a debugger attached once is enough.");
        return;
    }
    bool expected = false;
    if (!g_busy.compare_exchange_strong(expected, true)) {
        completion(@"The code memory is already being prepared.");
        return;
    }
    const int mode = f.simulator ? GTA6RT_JIT_MODE_SPLIT_STANDIN : GTA6RT_JIT_MODE_SPLIT;
    const uint32_t waitMs = f.simulator ? 0 : kWaitForDebuggerMillis;
    [VIaLog add:f.simulator ? @"Preparing the JIT code memory (simulator stand-in, no debugger)"
                            : @"Preparing the JIT code memory: waiting for the debugger for up to five minutes"];
    if (!f.simulator) {
        if ([NSThread isMainThread]) BeginKeepAlive();
        else dispatch_async(dispatch_get_main_queue(), ^{ BeginKeepAlive(); });
    }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const int rc = gta6rt_ios_jit_acquire(mode, 0, waitMs);
        gta6rt_ios_jit_status st;
        gta6rt_ios_jit_status_get(&st);
        g_busy.store(false);
        NSString* error = nil;
        if (rc != GTA6RT_JIT_OK) {
            NSString* message = [NSString stringWithUTF8String:st.message] ?: @"no reason given";
            error = [NSString stringWithFormat:@"%@ (result %d, step %d)", message, rc, st.stage];
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            EndKeepAlive();
            if (error) [VIaLog error:@"Preparing the JIT code memory failed: %@", error];
            else [VIaLog add:@"The JIT code memory is ready"];
            completion(error);
        });
    });
}

+ (void)openStikDebug:(void (^_Nullable)(BOOL opened))completion {
    NSString* bundle = NSBundle.mainBundle.bundleIdentifier ?: @"";
    const std::string link = via::app::stikdebug_enable_jit_url(bundle.UTF8String, static_cast<int>(getpid()));
    NSURL* url = [NSURL URLWithString:[NSString stringWithUTF8String:link.c_str()]];
    if (!url) {
        [VIaLog error:@"The StikDebug link could not be made"];
        if (completion) completion(NO);
        return;
    }
    [VIaLog add:@"Opening StikDebug for this process (pid %d)", static_cast<int>(getpid())];
    [UIApplication.sharedApplication openURL:url options:@{} completionHandler:^(BOOL opened) {
        if (opened) [VIaLog add:@"StikDebug opened"];
        else [VIaLog error:@"StikDebug did not open: it is probably not installed"];
        if (completion) completion(opened);
    }];
}

+ (NSString*)reportText {
    NSMutableString* text = [NSMutableString stringWithUTF8String:via::app::format_jit_report([self facts]).c_str()];
    if (EngineJitLinked()) {
        gta6rt_ios_jit_status st;
        gta6rt_ios_jit_status_get(&st);
        NSString* steps = [NSString stringWithUTF8String:st.log];
        if (steps.length) {
            [text appendString:@"steps the engine took:\n"];
            for (NSString* line in [steps componentsSeparatedByString:@"\n"])
                if (line.length) [text appendFormat:@"  %@\n", line];
        }
    }
    return text;
}

@end
