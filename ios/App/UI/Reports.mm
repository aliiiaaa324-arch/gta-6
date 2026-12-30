#import "Reports.h"

#include <unistd.h>

#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "LogBuffer.h"

#include "ErrorReport.h"
#include "RunLog.h"

using via::app::ns_of;
using via::app::std_of;

static NSString* const kAllowed = @"via.sendErrors";  // absent: not asked yet
static NSString* const kSentRun = @"via.sentRun";     // the start time of the run that was sent
static constexpr size_t kMost = 4 << 20;              // Discord takes files up to 10 MB
static constexpr int kMostOfTheApp = 3;               // reports of the app's own errors while it is open

@implementation VIaReports {
    __weak UIViewController* _root;
    BOOL _asking, _sending, _waiting;
    uint64_t _seen;  // the newest error of the app that was sent
    int _ofTheApp;
}

static VIaReports* gReports;

static NSString* Webhook() {
    id value = [NSBundle.mainBundle objectForInfoDictionaryKey:@"VIALogWebhook"];
    return [value isKindOfClass:NSString.class] && via::app::is_discord_webhook(std_of(value)) ? value : nil;
}

static std::vector<std::pair<std::string, std::string>> Folders() {
    return {{std_of(NSHomeDirectory()), "<app>"}, {std_of(NSBundle.mainBundle.bundlePath), "<bundle>"}, {[VIaGame.shared scan].package_dir, "<game>"}};
}

+ (BOOL)possible { return Webhook() != nil; }
+ (BOOL)allowed { return [NSUserDefaults.standardUserDefaults boolForKey:kAllowed]; }
+ (void)setAllowed:(BOOL)yes {
    [NSUserDefaults.standardUserDefaults setBool:yes forKey:kAllowed];
    [gReports look];
}

+ (void)startOver:(UIViewController*)root {
    if (gReports || !self.possible) return;
    gReports = [VIaReports new];
    gReports->_root = root;
    for (NSNotificationName name in @[ VIaLogDidChange, UIApplicationDidBecomeActiveNotification ])
        [NSNotificationCenter.defaultCenter addObserver:gReports selector:@selector(lookSoon) name:name object:nil];
    [gReports lookSoon];
}

// Errors come in groups: one report holds them all.
- (void)lookSoon {
    if (_waiting) return;
    _waiting = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        self->_waiting = NO;
        [self look];
    });
}

- (std::string)badRun:(via::app::RunLogState*)run {
    *run = via::app::run_log_state([VIaEngineBridge runLogDirectory].fileSystemRepresentation, static_cast<uint32_t>(getpid()), 0);
    if (!via::app::ended_badly(*run) || [ns_of(run->started) isEqualToString:[NSUserDefaults.standardUserDefaults stringForKey:kSentRun]]) return {};
    return run->started;
}

// The app's own errors that are new. What the developer build repeats of the last run is not one of them: that is in the run's log.
- (std::vector<via::app::LogEntry>)newErrors {
    const via::app::LogSource app = via::app::LogSource::App;
    std::vector<via::app::LogEntry> all;
    for (const auto& e : VIaLogStore().newest(via::app::LogLevel::Error, 50, &app))
        if (e.seq > _seen && e.text.rfind("last ", 0) != 0 && e.text.rfind("Last engine run", 0) != 0) all.push_back(e);
    return all;
}

- (void)look {
    if (_sending || _asking || VIaGame.shared.playing || VIaEngineBridge.running || UIApplication.sharedApplication.applicationState != UIApplicationStateActive) return;
    via::app::RunLogState run;
    const std::string started = [self badRun:&run];
    const std::vector<via::app::LogEntry> errors = _ofTheApp < kMostOfTheApp ? [self newErrors] : std::vector<via::app::LogEntry>{};
    if (started.empty() && errors.empty()) return;
    if (![NSUserDefaults.standardUserDefaults objectForKey:kAllowed]) return [self ask];
    if (!VIaReports.allowed) return;
    if (!started.empty()) return [self sendRun:run];
    [self sendErrors:errors];
}

- (void)ask {
    if (!_root || _root.presentedViewController) return;  // later: every new line of the log asks again
    _asking = YES;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:@"Send error logs?"
        message:@"When something goes wrong, the app sends its log to Pocket VI's Discord, where others can read it: what the engine and the app wrote, this iPhone's model and iOS version, and your settings. The paths of your folders are taken out. You can change this under Support, Help."
        preferredStyle:UIAlertControllerStyleAlert];
    void (^answer)(BOOL) = ^(BOOL yes) {
        self->_asking = NO;
        VIaReports.allowed = yes;
    };
    [a addAction:[UIAlertAction actionWithTitle:@"Don't send" style:UIAlertActionStyleCancel handler:^(UIAlertAction*) { answer(NO); }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Send" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) { answer(YES); }]];
    [_root presentViewController:a animated:YES completion:nil];
}

- (void)sendRun:(const via::app::RunLogState&)run {
    NSString* started = ns_of(run.started);
    const std::string dir = [VIaEngineBridge runLogDirectory].fileSystemRepresentation;
    const std::string what = via::app::run_log_summary(run), of = run.frame_test ? "Frame test: " : "";
    const uint64_t bytes = run.log_bytes;
    const auto folders = Folders();
    _sending = YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        std::string text = via::app::run_log_read_tail(dir, kMost);
        const via::app::RunEnd end = via::app::run_end(text);
        if (bytes > kMost) {  // its beginning names the phone, the settings and the game's folder
            NSData* head = [[NSFileHandle fileHandleForReadingAtPath:ns_of(via::app::run_log_path(dir))] readDataUpToLength:8192 error:nil];
            text = std::string(static_cast<const char*>(head.bytes), head.length) + "\n[...]\n" + text;
        }
        [self send:via::app::without_folders(text, folders) title:of + (end.headline.empty() ? what : end.headline) then:^{ [NSUserDefaults.standardUserDefaults setObject:started forKey:kSentRun]; }];
    });
}

- (void)sendErrors:(const std::vector<via::app::LogEntry>&)errors {
    const uint64_t newest = errors.back().seq;
    const std::string first = errors.back().text;
    _sending = YES;
    const std::string text = via::app::without_folders(std_of([VIaLog text]), Folders());
    [self send:text title:via::app::without_folders(first, Folders()) then:^{
        self->_seen = newest;
        ++self->_ofTheApp;
    }];
}

- (void)send:(const std::string&)text title:(const std::string&)title then:(void (^)(void))done {
    NSString* name = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleDisplayName"];
    NSString* version = [NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"];
    NSString* commit = [NSBundle.mainBundle objectForInfoDictionaryKey:@"VIACommit"];
    NSString* message = [NSString stringWithFormat:@"**%@**\n%@ · iOS %@ · %@ %@ %@", ns_of(title.substr(0, 600)), [VIaDeviceInfo modelIdentifier], [VIaDeviceInfo systemVersion], name, version, commit ?: @""];
    NSString* boundary = NSUUID.UUID.UUIDString;
    const std::string body = via::app::webhook_body(std_of(boundary), std_of(message), "pocket-vi-log.txt", text);
    NSMutableURLRequest* request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:Webhook()]];
    request.HTTPMethod = @"POST";
    [request setValue:[@"multipart/form-data; boundary=" stringByAppendingString:boundary] forHTTPHeaderField:@"Content-Type"];
    NSURLSession* session = [NSURLSession sessionWithConfiguration:NSURLSessionConfiguration.ephemeralSessionConfiguration];
    [[session uploadTaskWithRequest:request fromData:[NSData dataWithBytes:body.data() length:body.size()] completionHandler:^(NSData*, NSURLResponse* response, NSError* error) {
        const NSInteger status = [response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse*)response).statusCode : 0;
        dispatch_async(dispatch_get_main_queue(), ^{
            // After a failure it stays unsent, and `_sending` stays set: the next opening of the app tries again.
            if (status / 100 != 2) return [VIaLog warn:@"The log was not sent to Discord: %@", error.localizedDescription ?: [NSString stringWithFormat:@"status %ld", (long)status]];
            self->_sending = NO;
            done();
            [VIaLog add:@"The log was sent to Discord"];
        });
    }] resume];
    [session finishTasksAndInvalidate];
}

@end
