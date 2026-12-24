#import "DiagnosticsViewController.h"

#import "Components.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GpuProbe.h"
#import "JitBridge.h"
#import "LogBuffer.h"
#import "MemoryProbe.h"
#import "RunLog.h"
#import "Setup.h"
#import "SigningInfo.h"
#import "TargetPhones.h"
#import "Theme.h"

static NSString* NS(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

// Where the execute test keeps its marker and results (survives the app being ended by the system).
static NSString* ProbeStateDir() {
    NSString* caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    NSString* dir = [caches stringByAppendingPathComponent:@"PortBeta"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

// What the bundled Vulkan driver says about this phone's GPU, asked once per launch (an instance is created and destroyed).
static const std::vector<via::app::ProbeRow>& GpuRows() {
    static std::vector<via::app::ProbeRow>* rows = nullptr;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        NSString* path = [VIaDeviceInfo bundledVulkanDriverPath];
        if (!path) {
            rows = new std::vector<via::app::ProbeRow>{
                {"driver", "Vulkan driver", via::app::ProbeStatus::Info, "libMoltenVK.dylib is not in this build"}};
        } else {
            rows = new std::vector<via::app::ProbeRow>(
                via::app::evaluate_gpu_caps(via::app::query_vulkan_driver(path.fileSystemRepresentation)));
        }
    });
    return *rows;
}

static VIaStatus StatusFor(via::app::ProbeStatus s) {
    switch (s) {
        case via::app::ProbeStatus::Ok: return VIaStatusOK;
        case via::app::ProbeStatus::Refused: return VIaStatusBad;
        default: return VIaStatusInfo;
    }
}

static VIaStatus StatusFor(via::app::JitHealth h) {
    switch (h) {
        case via::app::JitHealth::Ready: return VIaStatusOK;
        case via::app::JitHealth::Needs: return VIaStatusWarn;
        case via::app::JitHealth::Failed: return VIaStatusBad;
        case via::app::JitHealth::Waiting:
        case via::app::JitHealth::Unavailable: break;
    }
    return VIaStatusInfo;
}

static VIaStatus StatusFor(via::app::Fit f) {
    switch (f) {
        case via::app::Fit::Fits: return VIaStatusOK;
        case via::app::Fit::Tight: return VIaStatusWarn;
        case via::app::Fit::TooSmall: return VIaStatusBad;
        case via::app::Fit::Unknown: break;
    }
    return VIaStatusInfo;
}

static VIaStatus StatusFor(via::app::ExecuteAttempt::Outcome o) {
    using O = via::app::ExecuteAttempt::Outcome;
    switch (o) {
        case O::Ran: return VIaStatusOK;
        case O::Skipped: return VIaStatusInfo;
        default: return VIaStatusBad;
    }
}

static UITextView* TextBox(NSString* text, CGFloat font, CGFloat height) {
    UITextView* t = [UITextView new];
    t.editable = NO;
    t.backgroundColor = VIaTheme.background;
    t.textColor = [UIColor colorWithWhite:1 alpha:0.82];
    t.font = [VIaTheme mono:font];
    t.layer.cornerRadius = 12;
    t.textContainerInset = UIEdgeInsetsMake(10, 8, 10, 8);
    t.text = text;
    [t.heightAnchor constraintEqualToConstant:height].active = YES;
    return t;
}

static UIView* CopyButton(NSString* title, NSString* (^text)(void)) {
    return [VIaGradientButton buttonWithTitle:title symbol:@"doc.on.doc" style:VIaButtonStyleSecondary tapped:^(UIView*) {
        UIPasteboard.generalPasteboard.string = text();
        [VIaLog add:@"%@: copied to the clipboard", title];
    }];
}

@implementation VIaDiagnosticsViewController {
    NSTimer* _timer;
    UITextView* _log;
    NSMutableDictionary<NSString*, UILabel*>* _live;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(logChanged) name:VIaLogDidChange object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(lookNow) name:VIaSetupDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    __weak VIaDiagnosticsViewController* weak = self;
    _timer = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer*) { [weak refreshLive]; }];
}
- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_timer invalidate];
}

- (NSString*)watched {
    const via::app::JitFacts f = [VIaJit facts];
    return [NSString stringWithFormat:@"%d|%d|%d|%d|%@", static_cast<int>(f.arena), f.attached, f.debugged, VIaSetup.shared.testing, VIaSetup.shared.testReport];
}

- (UIView*)liveRow:(NSString*)key {
    UIView* r = [VIaRows key:key value:@""];
    _live[key] = (UILabel*)((UIStackView*)r).arrangedSubviews.lastObject;
    return r;
}

- (void)rebuild {
    [self resetContentWithTitle:@"This phone" subtitle:@"Everything the app measures here" logo:NO];
    UIStackView* c = self.content;
    _live = [NSMutableDictionary new];
    [self addTargetPhonesCardTo:c];
    [self addJitCardTo:c];
    [self addSigningCardTo:c];
    [self addSelfTestCardTo:c];
    [self addLastRunCardTo:c];

    // ---- the GPU layer: what the D3D12-on-Vulkan layer needs, asked of this phone's driver
    {
        VIaCardView* gpu = [[VIaCardView alloc] initWithTitle:@"GPU layer (Vulkan on Metal)" symbol:@"square.stack.3d.up"];
        const std::vector<via::app::ProbeRow>& g = GpuRows();
        int wantsOK = 0, wants = 0;
        NSMutableArray<NSString*>* absent = [NSMutableArray new];
        for (const auto& r : g) {
            // BC textures and Int64 are Info rows for the CI comparison, but the title does not run without them: they get a row of
            // their own (green when there, amber with the consequence when not) instead of a place in the "optional" count.
            const bool needed = r.key == "want_bc" || r.key == "want_int64";
            if (r.key.rfind("want_", 0) == 0 && !needed) {
                ++wants;
                if (r.detail == "available") ++wantsOK; else [absent addObject:NS(r.title)];
                continue;
            }
            const VIaStatus st = needed ? (r.detail == "available" ? VIaStatusOK : VIaStatusWarn) : StatusFor(r.status);
            [gpu.stack addArrangedSubview:[VIaRows status:st text:NS(r.title) detail:NS(r.detail)]];
        }
        if (wants)
            [gpu.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                       text:[NSString stringWithFormat:@"Optional features: %d of %d available", wantsOK, wants]
                                                     detail:absent.count ? [@"Not available: " stringByAppendingString:[absent componentsJoinedByString:@", "]] : nil]];
        [gpu.stack addArrangedSubview:[VIaRows caption:@"Asked of the driver on this phone; nothing here is assumed. The report you copy below lists every row."]];
        [c addArrangedSubview:gpu];
    }

    // ---- memory and JIT, measured by doing it (nothing is guessed)
    VIaCardView* mem = [[VIaCardView alloc] initWithTitle:@"Memory and JIT checks" symbol:@"memorychip"];
    const std::vector<via::app::ProbeRow> probeRows = via::app::run_memory_probe();
    for (const auto& r : probeRows)
        [mem.stack addArrangedSubview:[VIaRows status:StatusFor(r.status) text:NS(r.title) detail:NS(r.detail)]];
    [mem.stack addArrangedSubview:[VIaRows separator]];
    const std::vector<via::app::ExecuteAttempt> attempts = via::app::load_execute_results(ProbeStateDir().UTF8String);
    if (attempts.empty()) {
        [mem.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Code execution test: not run yet"
                                                 detail:@"Makes a few bytes of machine code and runs them, in up to four ways. Only you start it."]];
    } else {
        for (const auto& a : attempts)
            [mem.stack addArrangedSubview:[VIaRows status:StatusFor(a.outcome)
                                                       text:[NSString stringWithFormat:@"%@: %@", NS(a.scheme), NS(std::string(via::app::outcome_name(a.outcome)))]
                                                     detail:NS(a.detail)]];
    }
    __weak VIaDiagnosticsViewController* weak = self;
    [mem.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Run code execution test" symbol:@"play.circle" style:VIaButtonStyleSecondary
                                                              tapped:^(UIView*) { [weak runExecuteTest]; }]];
    if (!attempts.empty())
        [mem.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Forget the stored results" symbol:@"arrow.counterclockwise" style:VIaButtonStyleSecondary tapped:^(UIView*) {
            via::app::reset_execute_results(ProbeStateDir().UTF8String);
            [weak rebuild];
        }]];
    [mem.stack addArrangedSubview:[VIaRows caption:@"If iOS ends the app while a way runs, reopen it: that way is then reported as having ended the app and is not tried again."]];
    [c addArrangedSubview:mem];

    // ---- device
    VIaCardView* dev = [[VIaCardView alloc] initWithTitle:@"This device" symbol:@"iphone"];
    [dev.stack addArrangedSubview:[VIaRows key:@"Model" value:[VIaDeviceInfo modelIdentifier]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"iOS" value:[VIaDeviceInfo systemVersion]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"CPU cores" value:[NSString stringWithFormat:@"%ld", (long)[VIaDeviceInfo cpuCores]]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"Screen" value:[VIaDeviceInfo screenDescription]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"Memory" value:[VIaTheme formatBytes:[VIaDeviceInfo physicalMemory]]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"GPU" value:[VIaDeviceInfo metalDeviceName]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"Free storage" value:[VIaTheme formatBytes:[VIaDeviceInfo freeDiskBytes]]]];
    [dev.stack addArrangedSubview:[VIaRows separator]];
    [dev.stack addArrangedSubview:[self liveRow:@"App memory"]];
    [dev.stack addArrangedSubview:[self liveRow:@"Still allowed"]];
    [dev.stack addArrangedSubview:[self liveRow:@"Thermal"]];
    [dev.stack addArrangedSubview:[self liveRow:@"Low Power Mode"]];
    if ([VIaDeviceInfo isSimulator])
        [dev.stack addArrangedSubview:[VIaRows caption:@"Running in the iOS Simulator: memory and thermal figures describe the host Mac, not an iPhone."]];
    [c addArrangedSubview:dev];

    // ---- log
    VIaCardView* log = [[VIaCardView alloc] initWithTitle:@"Log" symbol:@"text.alignleft"];
    _log = TextBox([VIaLog text], 11, 170);
    [log.stack addArrangedSubview:_log];
    [log.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Share log" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary
                                                              tapped:^(UIView* b) { [weak share:[VIaLog text] from:b]; }]];
    [c addArrangedSubview:log];
    [c addArrangedSubview:CopyButton(@"Copy the whole report", ^{ return [weak reportText] ?: @""; })];
    [self logChanged];
    [self refreshLive];
}

// ---- the entitlements of this install (SigningInfo.h): memory limit and JIT depend on how the IPA was signed

- (void)addSigningCardTo:(UIStackView*)c {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Signing of this install" symbol:@"signature"];
    for (const auto& r : via::app::evaluate_signing(via::app::signing_facts_of_this_install(), [VIaDeviceInfo isSimulator])) {
        const VIaStatus st = r.level == via::app::Level::Ok ? VIaStatusOK : r.level == via::app::Level::Warn ? VIaStatusWarn : VIaStatusInfo;
        [card.stack addArrangedSubview:[VIaRows status:st text:NS(r.title) detail:NS(r.detail)]];
    }
    [card.stack addArrangedSubview:[VIaRows caption:@"Read from this install, not from the build: a signing tool replaces the signature and the profile, and can leave an entitlement out."]];
    [c addArrangedSubview:card];
}

// ---- the engine's saved output: what the last run printed, and how it ended (RunLog.h)

static via::app::RunLogState LastRunState(size_t lines) {
    return via::app::run_log_state(std::string([VIaEngineBridge runLogDirectory].fileSystemRepresentation), uint32_t(getpid()), lines);
}

- (void)addLastRunCardTo:(UIStackView*)c {
    using K = via::app::RunLogState::Kind;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Last engine run" symbol:@"doc.text.magnifyingglass"];
    const via::app::RunLogState st = LastRunState(30);
    VIaStatus status = VIaStatusInfo;
    NSString* detail = nil;
    switch (st.kind) {
        case K::NeverRun:
            detail = @"When you press Play, everything the engine prints is saved here, so that a run that ends the app can still be read afterwards.";
            break;
        case K::Running:
            detail = [NSString stringWithFormat:@"Started (UTC) %@.", NS(st.started)];
            break;
        case K::Returned:
            status = st.exit_code == 0 ? VIaStatusOK : VIaStatusBad;
            detail = [NSString stringWithFormat:@"Started (UTC) %@.", NS(st.started)];
            break;
        case K::EndedByTitle:
            status = st.exit_code == 0 ? VIaStatusInfo : VIaStatusWarn;
            detail = [NSString stringWithFormat:@"Started (UTC) %@. The title called ExitProcess, which closes the app; the last lines below show why it got there.", NS(st.started)];
            break;
        case K::EndedTheApp: {
            status = VIaStatusBad;
            const via::app::RunEnd end = via::app::run_end(via::app::run_log_read_tail([VIaEngineBridge runLogDirectory].fileSystemRepresentation, 1 << 20));
            NSString* why = !end.headline.empty() ? [NSString stringWithFormat:@"%@. %@", NS(end.headline), NS(end.detail)]
                            : !end.detail.empty() ? NS(end.detail)
                                                  : @"Either the engine crashed or iOS closed the app.";
            detail = [NSString stringWithFormat:@"Started (UTC) %@. %@", NS(st.started), why];
            break;
        }
    }
    [card.stack addArrangedSubview:[VIaRows status:status text:NS(via::app::run_log_summary(st)) detail:detail]];
    if (st.kind != K::NeverRun && !st.tail.empty()) {
        UITextView* tail = TextBox(NS(st.tail), 10, 200);
        [card.stack addArrangedSubview:tail];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (tail.text.length) [tail scrollRangeToVisible:NSMakeRange(tail.text.length - 1, 1)];
        });
        const std::string dir = [VIaEngineBridge runLogDirectory].fileSystemRepresentation;
        [card.stack addArrangedSubview:CopyButton(@"Copy the log", ^{ return NS(via::app::run_log_read_tail(dir, 256 * 1024)); })];
        __weak VIaDiagnosticsViewController* weak = self;
        [card.stack addArrangedSubview:[VIaGradientButton buttonWithTitle:@"Share the log file" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary tapped:^(UIView* b) {
            [weak share:[NSURL fileURLWithPath:NS(via::app::run_log_path(dir))] from:b];
        }]];
        [card.stack addArrangedSubview:[VIaRows caption:[NSString stringWithFormat:@"The whole log is %@ (the run before it is kept as well). It holds only what the engine and this app printed: no game files, no personal data.", [VIaTheme formatBytes:st.log_bytes]]]];
    }
    [c addArrangedSubview:card];
}

// ---- the two phones this port is built for (iPhone 17 Pro Max, iPhone 18 Pro Max), and what this phone's memory means for the title

- (void)addTargetPhonesCardTo:(UIStackView*)c {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Target phones" symbol:@"iphone"];
    const via::app::PhoneMatch phone = via::app::this_phone();
    NSString* name = NS(phone.name);
    switch (phone.phone) {
        case via::app::Phone::Iphone17ProMax:
        case via::app::Phone::Iphone18ProMax:
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK
                                                       text:[NSString stringWithFormat:@"%@: one of the two target phones", name]
                                                     detail:@"This port is built for the iPhone 17 Pro Max and the iPhone 18 Pro Max, and for nothing else."]];
            break;
        case via::app::Phone::NewerIphone:
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                       text:[NSString stringWithFormat:@"%@: not in this app's list", name]
                                                     detail:@"The list names the 18 Pro Max as iPhone19,3 and iPhone19,7 (taken from public device lists, not from a phone seen by this project). If this is an 18 Pro Max, the list is wrong; every figure below is measured on this phone either way."]];
            break;
        case via::app::Phone::OtherIphone:
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn
                                                       text:[NSString stringWithFormat:@"%@ is not one of the two target phones", name]
                                                     detail:@"It is not blocked, but nothing is tuned or tested for it."]];
            break;
        case via::app::Phone::Simulator:
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                       text:[NSString stringWithFormat:@"%@: no phone here", name]
                                                     detail:@"The memory rows below cannot be measured in the Simulator."]];
            break;
        case via::app::Phone::NotAnIphone:
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn
                                                       text:[NSString stringWithFormat:@"%@ is not an iPhone", name]
                                                     detail:@"This port is built for the iPhone 17 Pro Max and the iPhone 18 Pro Max."]];
            break;
    }
    [card.stack addArrangedSubview:[VIaRows separator]];
    for (const auto& r : via::app::evaluate_memory_fit(via::app::may_hold_bytes()))
        [card.stack addArrangedSubview:[VIaRows status:StatusFor(r.fit) text:NS(r.title) detail:NS(r.detail)]];
    [card.stack addArrangedSubview:[VIaRows caption:@"The needs are what the title held on a Mac (Series S profile, under Rosetta); no phone has run it yet. Both phones are reported to have 12 GB, but Apple does not publish it, so only the figures measured on this phone count."]];
    [c addArrangedSubview:card];
}

// ---- the JIT's code memory (JitBridge.h)

- (void)addJitCardTo:(UIStackView*)c {
    using namespace via::app;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"JIT (code memory)" symbol:@"bolt.fill"];
    const JitFacts f = [VIaJit facts];
    const JitAdvice a = advise(f);
    [card.stack addArrangedSubview:[VIaRows status:StatusFor(a.health) text:NS(a.headline) detail:NS(a.detail)]];
    if (f.engine_linked && !f.simulator) {
        [card.stack addArrangedSubview:[VIaRows separator]];
        [card.stack addArrangedSubview:[VIaRows key:@"Phone has TXM" value:NS(txm_name(f.txm))]];
        [card.stack addArrangedSubview:[VIaRows key:@"Debugger attached now" value:f.attached ? @"yes" : @"no"]];
        [card.stack addArrangedSubview:[VIaRows key:@"CS_DEBUGGED flag" value:f.debugged ? @"set" : @"not set"]];
        if (a.needs_split) {
            NSString* arena = @"not prepared";
            if (f.arena == ArenaState::Ready)
                arena = [NSString stringWithFormat:@"%@ ready%@", [VIaTheme formatBytes:f.arena_bytes],
                                                    f.prepare_millis ? [NSString stringWithFormat:@", prepared in %@", NS(format_millis(f.prepare_millis))] : @""];
            else if (f.arena == ArenaState::Working) arena = @"being prepared";
            else if (f.arena == ArenaState::WaitingForDebugger) arena = @"waiting for the debugger";
            else if (f.arena == ArenaState::Failed) arena = @"failed";
            [card.stack addArrangedSubview:[VIaRows key:@"Code arena" value:arena]];
        }
        if (a.can_open_stikdebug) [card.stack addArrangedSubview:[VIaRows key:@"StikDebug" value:[VIaJit stikDebugInstalled] ? @"found on this phone" : @"not found"]];
    }
    if (f.engine_linked) [card.stack addArrangedSubview:CopyButton(@"Copy the JIT report", ^{ return [VIaJit reportText]; })];
    [card.stack addArrangedSubview:[VIaRows caption:f.simulator
        ? @"The Simulator runs on an ordinary mapping. The stand-in makes the two-mapping arena of a phone with TXM without a debugger, to test everything but the debugger's part."
        : @"StikDebug has to be installed and set up on this phone first (its pairing file and the loopback VPN), and connected before you press the button; it may ask you to confirm. This app only opens it and waits for its debugger. StikDebug enables JIT only for an app signed with get-task-allow, a development profile. Nothing here has been run on a phone yet."]];
    [c addArrangedSubview:card];
}

// ---- the engine self-test: real x86-64 code through FEXCore in this process (host/src/ios_selftest.cpp)

- (void)addSelfTestCardTo:(UIStackView*)c {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Engine self-test" symbol:@"cpu"];
    NSString* report = VIaSetup.shared.testReport;
    if (![VIaEngineBridge selfTestAvailable]) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"Not part of this build" detail:@"This build has no engine in it, so there is no x86-64 translation to test."]];
    } else if (VIaSetup.shared.testing) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"Running" detail:@"Real x86-64 code is being translated and run. This takes a few seconds."]];
    } else if (!report.length) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:@"Not run yet" detail:@"The Setup page runs it once the code memory is ready."]];
    } else {
        NSString* line = via::app::self_test_result_line(report) ?: @"the report has no result line";
        [card.stack addArrangedSubview:[VIaRows status:via::app::self_test_passed(report) ? VIaStatusOK : VIaStatusBad text:[@"Last run: " stringByAppendingString:line] detail:nil]];
        [card.stack addArrangedSubview:TextBox(report, 10, 300)];
        [card.stack addArrangedSubview:CopyButton(@"Copy the self-test report", ^{ return report; })];
    }
    [card.stack addArrangedSubview:[VIaRows caption:@"It starts no game and loads no game data. Passing shows that x86-64 code can be translated and run in this app on this device; it does not show that GTA VI runs."]];
    [c addArrangedSubview:card];
}

- (void)logChanged {
    _log.text = [VIaLog text];
    if (_log.text.length) [_log scrollRangeToVisible:NSMakeRange(_log.text.length - 1, 1)];
}

- (void)refreshLive {
    _live[@"App memory"].text = [VIaTheme formatBytes:[VIaDeviceInfo residentMemory]];
    _live[@"Still allowed"].text = [VIaTheme formatBytes:[VIaDeviceInfo availableMemory]];
    UILabel* th = _live[@"Thermal"];
    th.text = [VIaDeviceInfo thermalStateName];
    th.textColor = [VIaDeviceInfo thermalLevel] == 0 ? VIaTheme.ok : VIaTheme.warn;
    _live[@"Low Power Mode"].text = [VIaDeviceInfo lowPowerMode] ? @"on" : @"off";
}

- (NSString*)reportText {
    NSMutableString* head = [NSMutableString stringWithString:@"GTA VI Port device report (memory, JIT, GPU)\n"];
    [head appendFormat:@"device: %@, iOS %@%@\n", [VIaDeviceInfo modelIdentifier], [VIaDeviceInfo systemVersion],
                       [VIaDeviceInfo isSimulator] ? @" (Simulator)" : @""];
    [head appendFormat:@"memory: %@, still allowed for this app: %@\n", [VIaTheme formatBytes:[VIaDeviceInfo physicalMemory]],
                       [VIaTheme formatBytes:[VIaDeviceInfo availableMemory]]];
    [head appendFormat:@"engine linked: %@\n%@", [VIaEngineBridge state] == VIaEngineStateLinked ? @"yes" : @"no", [VIaJit reportText]];
    [head appendFormat:@"\n\n%@", NS(via::app::format_target_report(via::app::this_phone(), [VIaDeviceInfo physicalMemory], via::app::may_hold_bytes(),
                                                                       via::app::evaluate_memory_fit(via::app::may_hold_bytes())))];
    [head appendFormat:@"\n%@", NS(via::app::format_signing_report(via::app::signing_facts_of_this_install()))];
    [head appendFormat:@"\n%@", NS(via::app::format_gpu_report(GpuRows()))];
    {
        const via::app::RunLogState st = LastRunState(40);
        [head appendFormat:@"\nlast engine run: %@%@\n", NS(via::app::run_log_summary(st)), st.started.empty() ? @"" : [@", started (UTC) " stringByAppendingString:NS(st.started)]];
        if (!st.tail.empty()) [head appendFormat:@"%@\n", NS(st.tail)];
    }
    const std::string text = via::app::format_report(head.UTF8String, via::app::run_memory_probe(),
                                                     via::app::load_execute_results(ProbeStateDir().UTF8String));
    return NS(text);
}

- (void)runExecuteTest {
    UIAlertController* a = [UIAlertController
        alertControllerWithTitle:@"Run the code execution test?"
                         message:@"The app makes a few bytes of machine code and runs them, in up to four different ways. If iOS does "
                                 @"not allow one of them it may close the app; reopen it and the result shows which way did. "
                                 @"Nothing on your phone is changed."
                  preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    __weak VIaDiagnosticsViewController* weakSelf = self;
    [a addAction:[UIAlertAction actionWithTitle:@"Run" style:UIAlertActionStyleDestructive handler:^(UIAlertAction*) {
        NSString* dir = ProbeStateDir();
        [VIaLog add:@"Code execution test started"];
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            const auto attempts = via::app::run_execute_probe(dir.UTF8String);
            dispatch_async(dispatch_get_main_queue(), ^{
                for (const auto& at : attempts)
                    [VIaLog add:@"execute test %@: %@: %@", NS(at.scheme), NS(std::string(via::app::outcome_name(at.outcome))), NS(at.detail)];
                [weakSelf rebuild];
            });
        });
    }]];
    [self presentViewController:a animated:YES completion:nil];
}

@end
