#import "Reports.h"

#include <unistd.h>

#include <memory>

#import "Banner.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "LogBuffer.h"
#import "Settings.h"

#include "ErrorReport.h"
#include "LogLines.h"
#include "RunLog.h"

using via::app::ns_of;
using via::app::std_of;

static NSString* const kAllowed = @"via.sendErrors";  // absent: on
static NSString* const kTold = @"via.toldOfReports";  // the note was on the screen
static NSString* const kSentRun = @"via.sentRun";     // the start time of the run that was sent
static constexpr size_t kMost = 4 << 20;              // Discord takes files up to 10 MB
static constexpr size_t kMostWhileItRuns = 1 << 20;
static constexpr int kMostOfTheApp = 3;               // reports of the app's own errors while it is open
static constexpr int kTries = 5;                      // of sending, a minute apart; then the next opening of the app
static constexpr NSTimeInterval kNote = 8, kEvery = 20;

@implementation VIaReports {
    __weak UIViewController* _root;
    BOOL _sending, _waiting;
    uint64_t _seen;  // the newest error of the app that was sent
    int _ofTheApp, _failed;
    // Of a game that runs: what it printed since the last look, its first error, and the start of the last run that was sent for one.
    std::unique_ptr<via::app::FileTail> _tail;
    dispatch_queue_t _reading;
    std::string _firstError;
    NSString* _sentWhileItRan;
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
+ (BOOL)allowed {
    NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
    return ![d objectForKey:kAllowed] || [d boolForKey:kAllowed];
}
+ (void)setAllowed:(BOOL)yes {
    [NSUserDefaults.standardUserDefaults setBool:yes forKey:kAllowed];
    [NSUserDefaults.standardUserDefaults setBool:YES forKey:kTold];
    [gReports look];
}

+ (void)startOver:(UIViewController*)root {
    if (gReports || !self.possible) return;
    gReports = [VIaReports new];
    gReports->_root = root;
    for (NSNotificationName name in @[ VIaLogDidChange, UIApplicationDidBecomeActiveNotification ])
        [NSNotificationCenter.defaultCenter addObserver:gReports selector:@selector(lookSoon) name:name object:nil];
    gReports->_reading = dispatch_queue_create("reports", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    gReports->_tail = std::make_unique<via::app::FileTail>(via::app::run_log_path([VIaEngineBridge runLogDirectory].fileSystemRepresentation), true);
    [NSTimer scheduledTimerWithTimeInterval:kEvery target:gReports selector:@selector(followRun) userInfo:nil repeats:YES];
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
    if (_sending || !VIaReports.allowed || VIaGame.shared.playing || VIaEngineBridge.running || UIApplication.sharedApplication.applicationState != UIApplicationStateActive) return;
    via::app::RunLogState run;
    const std::string started = [self badRun:&run];
    const std::vector<via::app::LogEntry> errors = _ofTheApp < kMostOfTheApp ? [self newErrors] : std::vector<via::app::LogEntry>{};
    if (started.empty() && errors.empty()) return;
    if (![self told]) return;
    if (!started.empty()) return [self sendRun:run whileItRan:{}];
    [self sendErrors:errors];
}

// Says on the screen that logs are sent, once, and leaves time to switch it off before the first one.
- (BOOL)told {
    if ([NSUserDefaults.standardUserDefaults boolForKey:kTold]) return YES;
    UIWindow* window = _root.view.window;
    if (!window || _waiting) return NO;
    VIaBanner(@"When something goes wrong, the app sends its log to Pocket VI's Discord. You can turn that off under Support, Help.", window, kNote);
    _waiting = YES;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(kNote * NSEC_PER_SEC)), dispatch_get_main_queue(), ^{
        self->_waiting = NO;
        [NSUserDefaults.standardUserDefaults setBool:YES forKey:kTold];
        [self look];
    });
    return NO;
}

// A game that prints errors and goes on, as one that stays black: its log goes once, a while after the first of them.
- (void)followRun {
    if (!VIaEngineBridge.running) return;
    dispatch_async(_reading, ^{
        std::string bytes, first;
        via::app::LineSplitter lines;
        const auto line = [&](const std::string& text) {
            if (first.empty() && via::app::classify_line(text) == via::app::LogLevel::Error) first = text;
        };
        for (int i = 0; i < 16 && self->_tail->read(1 << 20, &bytes); ++i) {
            lines.feed(bytes, line);
            bytes.clear();
        }
        lines.flush(line);
        dispatch_async(dispatch_get_main_queue(), ^{ [self runPrinted:first]; });
    });
}

- (void)runPrinted:(const std::string&)error {
    const via::app::RunLogState run = via::app::run_log_state([VIaEngineBridge runLogDirectory].fileSystemRepresentation, static_cast<uint32_t>(getpid()), 0);
    if (run.kind != via::app::RunLogState::Kind::Running || [ns_of(run.started) isEqualToString:_sentWhileItRan]) return _firstError.clear();
    if (_firstError.empty()) {
        _firstError = error;  // sent the next time, with what follows it
        return;
    }
    if (_sending || !VIaReports.allowed || ![self told]) return;
    [self sendRun:run whileItRan:_firstError];
}

- (void)sendRun:(const via::app::RunLogState&)run whileItRan:(const std::string&)error {
    NSString* started = ns_of(run.started);
    const std::string dir = [VIaEngineBridge runLogDirectory].fileSystemRepresentation;
    const std::string what = via::app::run_log_summary(run), of = run.frame_test ? "Frame test: " : "", first = error;
    const uint64_t bytes = run.log_bytes;
    const size_t most = first.empty() ? kMost : kMostWhileItRuns;
    const auto folders = Folders();
    _sending = YES;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
        std::string text = via::app::run_log_read_tail(dir, most);
        const via::app::RunEnd end = first.empty() ? via::app::run_end(text) : via::app::RunEnd{"While it runs: " + first, {}, {}};
        if (bytes > most) {  // its beginning names the phone, the settings and the game's folder
            NSData* head = [[NSFileHandle fileHandleForReadingAtPath:ns_of(via::app::run_log_path(dir))] readDataUpToLength:8192 error:nil];
            text = std::string(static_cast<const char*>(head.bytes), head.length) + "\n[...]\n" + text;
        }
        const std::string title = via::app::without_folders(of + (end.headline.empty() ? what : end.headline), folders), log = via::app::without_folders(text, folders);
        const bool running = !first.empty();
        dispatch_async(dispatch_get_main_queue(), ^{
            [self send:log title:title then:^{
                if (running) self->_sentWhileItRan = started;
                else [NSUserDefaults.standardUserDefaults setObject:started forKey:kSentRun];
            }];
        });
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

- (void)send:(const std::string&)log title:(const std::string&)title then:(void (^)(void))done {
    const std::string text = via::app::without_player(log, [VIaSettings.shared valueOf:"name"]);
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
            if (status / 100 != 2) {
                [VIaLog warn:@"The log was not sent to Discord: %@", error.localizedDescription ?: [NSString stringWithFormat:@"status %ld", (long)status]];
                if (++self->_failed < kTries) dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
                    self->_sending = NO;
                    [self look];
                });
                return;  // `_sending` stays set after the last try
            }
            self->_sending = NO;
            self->_failed = 0;
            done();
            [VIaLog add:@"The log was sent to Discord"];
            if (UIWindow* window = VIaEngineBridge.running ? nil : self->_root.view.window) VIaBanner(@"Error log sent. Support, Help has the switch for it.", window);
        });
    }] resume];
    [session finishTasksAndInvalidate];
}

@end
