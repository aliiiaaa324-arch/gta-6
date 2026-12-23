#import "DiagnosticsViewController.h"

#import "Components.h"
#import "Console.h"
#import "DeveloperMode.h"
#import "DeveloperViewController.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GameFolder.h"
#import "GpuProbe.h"
#import "JitBridge.h"
#import "LogBuffer.h"
#import "MemoryProbe.h"
#import "RunLog.h"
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

@implementation VIaDiagnosticsViewController {
    __weak UISegmentedControl* _consoleState;
    NSTimer* _timer;
    UITextView* _log;
    NSMutableDictionary<NSString*, UILabel*>* _live;
    BOOL _selfTestRunning;
    NSString* _selfTestReport;  // the report of a run made in this launch; older ones are read from the state directory
    NSString* _jitSignature;    // what the JIT card showed at the last rebuild; the page is rebuilt when it changes
    NSDate* _jitWorkingSince;   // when the debugger started preparing the pages (a script that does not answer shows as endless work)
    NSString* _jitNote;         // the outcome of the last Enable JIT or Prepare tap, until the next one
    VIaDeveloperViewController* _developer;  // kept after it is closed, so that its results and a run in progress stay
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [VIaLog add:@"Device tab opened"];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(logChanged) name:VIaLogDidChange object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(consoleChanged) name:VIaConsoleDidChange object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(developerModeChanged) name:VIaDeveloperModeDidChange object:nil];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    [self rebuild];
    _timer = [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(refreshLive) userInfo:nil repeats:YES];
}
- (void)viewDidDisappear:(BOOL)animated {
    [super viewDidDisappear:animated];
    [_timer invalidate];
}

- (UIView*)liveRow:(NSString*)key {
    UIView* r = [VIaRows key:key value:@""];
    _live[key] = (UILabel*)((UIStackView*)r).arrangedSubviews.lastObject;
    return r;
}

- (void)rebuild {
    [self resetContentWithTitle:@"Device" subtitle:@"What this phone can do for the engine" logo:NO];
    UIStackView* c = self.content;
    _live = [NSMutableDictionary new];
    if ([VIaDeveloperMode isDeveloperBuild]) [self addDeveloperCardTo:c];  // the normal build has no such card

    // ---- readiness
    VIaCardView* ready = [[VIaCardView alloc] initWithTitle:@"Readiness" symbol:@"checklist"];
    const BOOL linked = [VIaEngineBridge state] == VIaEngineStateLinked;
    const via::app::JitAdvice jitAdvice = [VIaJit advice];
    const uint64_t phys = [VIaDeviceInfo physicalMemory];
    const uint64_t free = [VIaDeviceInfo freeDiskBytes];
    [ready.stack addArrangedSubview:[VIaRows status:linked ? VIaStatusOK : VIaStatusBad
                                               text:linked ? @"Engine is part of this build" : @"Engine is not part of this build"
                                             detail:linked ? nil : @"The host is still being ported to iOS (gta6rt_host_ios_main is not linked)."]];
    [ready.stack addArrangedSubview:[VIaRows status:StatusFor(jitAdvice.health)
                                               text:NS(jitAdvice.headline)
                                             detail:jitAdvice.health == via::app::JitHealth::Ready ? nil : NS(jitAdvice.detail)]];
    // What iOS lets this app hold in total, against what the title held on a Mac (Series S profile, under Rosetta): see the Target
    // phones card for each phase. The status is that card's overall answer.
    const double heldGiB = ([VIaDeviceInfo residentMemory] + [VIaDeviceInfo availableMemory]) / double(1ull << 30);
    const via::app::Fit overall = via::app::overall_fit(via::app::evaluate_memory_fit(via::app::may_hold_bytes()));
    [ready.stack addArrangedSubview:[VIaRows status:StatusFor(overall)
                                               text:[NSString stringWithFormat:@"%.0f GB of memory, this app may hold about %.1f GiB", phys / 1e9, heldGiB]
                                             detail:[VIaDeviceInfo isSimulator]
                                                 ? @"Simulator: these figures describe the Mac."
                                                 : @"Measured on this phone with the increased-memory-limit entitlement. The Target phones card compares it with what the title held on a Mac, phase by phase."]];
    [ready.stack addArrangedSubview:[VIaRows status:free >= via::app::kLowFreeBytes ? VIaStatusOK : VIaStatusWarn
                                               text:[NSString stringWithFormat:@"%@ free storage", [VIaTheme formatBytes:free]]
                                             detail:@"A run writes its caches, the saves and the log here. An archive needs room for what it unpacks to; a folder is read where it is."]];
    NSString* vkSummary = nil;
    const BOOL vkOK = [VIaDeviceInfo probeVulkanDriver:&vkSummary];
    [ready.stack addArrangedSubview:[VIaRows status:vkOK ? VIaStatusOK : VIaStatusWarn
                                               text:vkOK ? @"Vulkan-to-Metal layer loads" : @"Vulkan-to-Metal layer not available"
                                             detail:vkSummary]];
    [ready.stack addArrangedSubview:[VIaRows status:VIaStatusOK
                                               text:[NSString stringWithFormat:@"GPU: %@", [VIaDeviceInfo metalDeviceName]]
                                             detail:[NSString stringWithFormat:@"GPU memory in use right now: %@. GPU and CPU memory share the same pool on iPhone.", [VIaTheme formatBytes:[VIaDeviceInfo gpuAllocatedBytes]]]]];
    [c addArrangedSubview:ready];
    [self addJitCardTo:c];
    [self addTargetPhonesCardTo:c];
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
    VIaGradientButton* run = [VIaGradientButton buttonWithTitle:@"Run code execution test" symbol:@"play.circle" style:VIaButtonStyleSecondary];
    [run addTarget:self action:@selector(runExecuteTapped:) forControlEvents:UIControlEventTouchUpInside];
    [mem.stack addArrangedSubview:run];
    VIaGradientButton* copy = [VIaGradientButton buttonWithTitle:@"Copy this report" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary];
    [copy addTarget:self action:@selector(copyReportTapped:) forControlEvents:UIControlEventTouchUpInside];
    [mem.stack addArrangedSubview:copy];
    if (!attempts.empty()) {
        VIaGradientButton* forget = [VIaGradientButton buttonWithTitle:@"Forget the stored results" symbol:@"arrow.counterclockwise" style:VIaButtonStyleSecondary];
        [forget addTarget:self action:@selector(forgetExecuteTapped:) forControlEvents:UIControlEventTouchUpInside];
        [mem.stack addArrangedSubview:forget];
    }
    [mem.stack addArrangedSubview:[VIaRows caption:@"If iOS ends the app while a way runs, reopen it: that way is then reported as having ended the app and is not tried again."]];
    [c addArrangedSubview:mem];

    // ---- device
    VIaCardView* dev = [[VIaCardView alloc] initWithTitle:@"This device" symbol:@"iphone"];
    [dev.stack addArrangedSubview:[VIaRows key:@"Model" value:[VIaDeviceInfo modelIdentifier]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"iOS" value:[VIaDeviceInfo systemVersion]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"CPU cores" value:[NSString stringWithFormat:@"%ld", (long)[VIaDeviceInfo cpuCores]]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"Screen" value:[VIaDeviceInfo screenDescription]]];
    [dev.stack addArrangedSubview:[VIaRows key:@"Memory" value:[VIaTheme formatBytes:phys]]];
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
    _log = [UITextView new];
    _log.editable = NO;
    _log.backgroundColor = VIaTheme.background;
    _log.textColor = [UIColor colorWithWhite:1 alpha:0.82];
    _log.font = [VIaTheme mono:11];
    _log.layer.cornerRadius = 12;
    _log.textContainerInset = UIEdgeInsetsMake(10, 8, 10, 8);
    [_log.heightAnchor constraintEqualToConstant:170].active = YES;
    [log.stack addArrangedSubview:_log];
    VIaGradientButton* share = [VIaGradientButton buttonWithTitle:@"Share log" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary];
    [share addTarget:self action:@selector(shareTapped:) forControlEvents:UIControlEventTouchUpInside];
    [log.stack addArrangedSubview:share];
    [c addArrangedSubview:log];
    [self logChanged];
    [self refreshLive];
}

// ---- developer options (DeveloperMode.h): this card exists in the developer build only. While the options are off it is the way in (a
// button that asks for the code); while they are on it is the way to the internal tests.

- (void)addDeveloperCardTo:(UIStackView*)c {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Developer options" symbol:@"hammer"];
    if ([VIaDeveloperMode enabled]) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusOK
                                                   text:@"On"
                                                 detail:@"Internal tests that run on this phone, with a report to copy. Seven taps on the title of the Library page turn this off again (no code is needed to turn it off)."]];
        VIaGradientButton* open = [VIaGradientButton buttonWithTitle:@"Open the internal tests" symbol:@"checkmark.shield" style:VIaButtonStylePrimary];
        open.accessibilityIdentifier = @"open-developer-tests";
        [open addTarget:self action:@selector(openDeveloperTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:open];
    } else {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Developer build"
                                                 detail:@"This is the developer version of the app. The internal tests (checks that run on this phone, not logic tests) turn on with the developer code. Seven taps on the title of the Library page ask for it too."]];
        VIaGradientButton* enter = [VIaGradientButton buttonWithTitle:@"Enter the developer code" symbol:@"key.fill" style:VIaButtonStylePrimary];
        enter.accessibilityIdentifier = @"enter-developer-code";
        [enter addTarget:self action:@selector(enterDeveloperCodeTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:enter];
    }
    [card.stack addArrangedSubview:[VIaRows separator]];
    [card.stack addArrangedSubview:[VIaRows caption:@"Console: the list of every error, warning and line of output, over every screen. Button leaves a small round button with the number of errors."]];
    UISegmentedControl* console = [[UISegmentedControl alloc] initWithItems:@[ @"Shown", @"Button", @"Off" ]];
    console.selectedSegmentIndex = VIaConsole.state;
    console.accessibilityIdentifier = @"console-state";
    [console addTarget:self action:@selector(consoleStateChosen:) forControlEvents:UIControlEventValueChanged];
    [card.stack addArrangedSubview:console];
    _consoleState = console;
    [c addArrangedSubview:card];
}

- (void)consoleStateChosen:(UISegmentedControl*)s { VIaConsole.state = static_cast<VIaConsoleState>(s.selectedSegmentIndex); }
- (void)consoleChanged { _consoleState.selectedSegmentIndex = VIaConsole.state; }

- (void)enterDeveloperCodeTapped:(UIView*)sender {
    [VIaDeveloperMode requestUnlockInWindow:self.view.window];
}

- (void)developerModeChanged {
    if (self.isViewLoaded) [self rebuild];
}

- (void)openDeveloperTapped:(UIView*)sender {
    [self openDeveloperTestsRunning:NO done:nil];
}

- (void)openDeveloperTestsRunning:(BOOL)runAll done:(void (^)(void))done {
    if (![VIaDeveloperMode enabled]) return;  // the options are off (always, in the normal build): no page, whoever asks
    if (!_developer) {
        __weak VIaDiagnosticsViewController* weakSelf = self;
        _developer = [[VIaDeveloperViewController alloc] initWithGameFacts:^NSDictionary<NSString*, id>* {
            VIaDiagnosticsViewController* s = weakSelf;
            return s.gameFacts ? s.gameFacts() : @{};
        }];
        _developer.modalPresentationStyle = UIModalPresentationFullScreen;
    }
    if (_developer.presentingViewController) return;
    VIaDeveloperViewController* dev = _developer;
    // From the tab bar: this page is not in the window yet when its tab was selected in the same turn of the run loop.
    [self.tabBarController ?: self presentViewController:dev animated:YES completion:^{
        if (runAll) [dev runAllTestsThen:done];
    }];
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
        case K::EndedTheApp:
            status = VIaStatusBad;
            detail = [NSString stringWithFormat:@"Started (UTC) %@. Either the engine crashed (its diagnostics are in the last lines below) or iOS closed the app, for example for memory (the [gov] lines show the memory use up to the end).", NS(st.started)];
            break;
    }
    [card.stack addArrangedSubview:[VIaRows status:status text:NS(via::app::run_log_summary(st)) detail:detail]];
    if (st.kind != K::NeverRun && !st.tail.empty()) {
        UITextView* tv = [UITextView new];
        tv.editable = NO;
        tv.backgroundColor = VIaTheme.background;
        tv.textColor = [UIColor colorWithWhite:1 alpha:0.82];
        tv.font = [VIaTheme mono:10];
        tv.layer.cornerRadius = 12;
        tv.textContainerInset = UIEdgeInsetsMake(10, 8, 10, 8);
        tv.text = NS(st.tail);
        [tv.heightAnchor constraintEqualToConstant:200].active = YES;
        [card.stack addArrangedSubview:tv];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (tv.text.length) [tv scrollRangeToVisible:NSMakeRange(tv.text.length - 1, 1)];
        });
        VIaGradientButton* copy = [VIaGradientButton buttonWithTitle:@"Copy the log" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary];
        [copy addTarget:self action:@selector(copyRunLogTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:copy];
        VIaGradientButton* share = [VIaGradientButton buttonWithTitle:@"Share the log file" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary];
        [share addTarget:self action:@selector(shareRunLogTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:share];
        [card.stack addArrangedSubview:[VIaRows caption:[NSString stringWithFormat:@"The whole log is %@ (the run before it is kept as well). It holds only what the engine and this app printed: no game files, no personal data.", [VIaTheme formatBytes:st.log_bytes]]]];
    }
    [c addArrangedSubview:card];
}

- (void)copyRunLogTapped:(UIView*)sender {
    const std::string text = via::app::run_log_read_tail(std::string([VIaEngineBridge runLogDirectory].fileSystemRepresentation), 256 * 1024);
    UIPasteboard.generalPasteboard.string = NS(text);
    [VIaLog add:@"Engine log copied to the clipboard (%zu bytes)", text.size()];
}

- (void)shareRunLogTapped:(UIView*)sender {
    NSURL* url = [NSURL fileURLWithPath:NS(via::app::run_log_path(std::string([VIaEngineBridge runLogDirectory].fileSystemRepresentation)))];
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ url ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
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

// How long the debugger has been at work on the pages: 0 up to 20 s, 1 from 20 s, 2 from 90 s. StikDebug's universal.js writes one byte per
// 16 KiB page in pipelined batches of 128 (StikDebug's JSDebugSupport.swift), so 256 MiB is 128 round trips and should take seconds;
// nobody has timed it on a phone. The legacy script of StikDebug does not know this app's break instruction and never lets the process
// go on, which looks like a preparation that never ends.
- (int)jitSlowTierFor:(const via::app::JitFacts&)f {
    if (f.arena != via::app::ArenaState::Working || !_jitWorkingSince) return 0;
    const NSTimeInterval s = -[_jitWorkingSince timeIntervalSinceNow];
    return s > 90 ? 2 : s > 20 ? 1 : 0;
}

// What the card shows, as one string: when it changes, the page is rebuilt, so the time tier is part of it.
- (NSString*)jitSignatureFor:(const via::app::JitFacts&)f advice:(const via::app::JitAdvice&)a {
    return [NSString stringWithFormat:@"%d|%@|%d|%d|%d|%d", static_cast<int>(a.health), NS(a.headline), f.attached, f.debugged, [VIaJit busy], [self jitSlowTierFor:f]];
}

- (void)addJitCardTo:(UIStackView*)c {
    using namespace via::app;
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"JIT (code memory)" symbol:@"bolt.fill"];
    const JitFacts f = [VIaJit facts];
    const JitAdvice a = advise(f);
    const BOOL busy = [VIaJit busy];
    if (f.arena == ArenaState::Working) {
        if (!_jitWorkingSince) _jitWorkingSince = [NSDate date];
    } else {
        _jitWorkingSince = nil;
    }
    _jitSignature = [self jitSignatureFor:f advice:a];
    [card.stack addArrangedSubview:[VIaRows status:StatusFor(a.health) text:NS(a.headline) detail:NS(a.detail)]];
    if (_jitNote.length) [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn text:_jitNote detail:nil]];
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
    const int slowTier = [self jitSlowTierFor:f];
    if (slowTier == 1)
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Still preparing"
                                                 detail:@"The debugger writes one byte into every 16 KiB page of the arena, in batches, over its loopback connection. That should take seconds; this app has not been timed on a phone yet."]];
    else if (slowTier == 2)
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusWarn
                                                   text:@"The debugger is taking very long"
                                                 detail:@"StikDebug is probably running another script. Quit this app, start it again, and let StikDebug use universal.js (the Enable JIT button asks for it by name)."]];
    if (f.engine_linked && a.can_prepare) {
        NSString* title = f.simulator ? @"Prepare the simulator stand-in"
                          : f.attached ? @"Prepare JIT" : @"Enable JIT with StikDebug";
        VIaGradientButton* go = [VIaGradientButton buttonWithTitle:busy ? @"Working..." : title symbol:@"bolt.fill" style:VIaButtonStylePrimary];
        go.enabled = !busy;
        [go addTarget:self action:@selector(jitPrepareTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:go];
    }
    if (f.engine_linked && !f.simulator && a.can_open_stikdebug && a.needs_split && f.arena != ArenaState::Ready) {
        VIaGradientButton* open = [VIaGradientButton buttonWithTitle:@"Open StikDebug" symbol:@"arrow.up.forward.app" style:VIaButtonStyleSecondary];
        [open addTarget:self action:@selector(jitOpenStikDebugTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:open];
    }
    if (f.engine_linked) {
        VIaGradientButton* copy = [VIaGradientButton buttonWithTitle:@"Copy the JIT report" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary];
        [copy addTarget:self action:@selector(jitCopyTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:copy];
    }
    [card.stack addArrangedSubview:[VIaRows caption:f.simulator
        ? @"The Simulator runs on an ordinary mapping. The stand-in makes the two-mapping arena of a phone with TXM without a debugger, to test everything but the debugger's part."
        : @"StikDebug has to be installed and set up on this phone first (its pairing file and the loopback VPN), and connected before you press the button; it may ask you to confirm. This app only opens it and waits for its debugger. StikDebug enables JIT only for an app signed with get-task-allow, a development profile. Nothing here has been run on a phone yet."]];
    [c addArrangedSubview:card];
}

- (void)startJitPrepare {
    _jitNote = nil;
    __weak VIaDiagnosticsViewController* weakSelf = self;
    [VIaJit prepare:^(NSString* error) {
        VIaDiagnosticsViewController* strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf->_jitNote = error;
        [strongSelf rebuild];
    }];
}

- (void)jitPrepareTapped:(UIView*)sender {
    const via::app::JitFacts f = [VIaJit facts];
    const BOOL needsDebugger = !f.simulator && !f.attached;
    [self startJitPrepare];
    if (needsDebugger) [self jitOpenStikDebugTapped:sender];
    [self rebuild];
}

- (void)jitOpenStikDebugTapped:(UIView*)sender {
    __weak VIaDiagnosticsViewController* weakSelf = self;
    [VIaJit openStikDebug:^(BOOL opened) {
        VIaDiagnosticsViewController* strongSelf = weakSelf;
        if (!strongSelf || opened) return;
        strongSelf->_jitNote = @"StikDebug did not open. Install it and set it up first (its pairing file and the loopback VPN), then try again.";
        [strongSelf rebuild];
    }];
}

- (void)jitCopyTapped:(UIView*)sender {
    UIPasteboard.generalPasteboard.string = [VIaJit reportText];
    [VIaLog add:@"JIT report copied to the clipboard"];
}

// For the screenshot run (RootViewController): the same as the Prepare button, without a tap.
- (void)prepareJitForScreenshot {
    [self startJitPrepare];
}

// ---- the engine self-test: real x86-64 code through FEXCore in this process (host/src/ios_selftest.cpp)

- (void)addSelfTestCardTo:(UIStackView*)c {
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Engine self-test" symbol:@"cpu"];
    if (![VIaEngineBridge selfTestAvailable]) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Not part of this build"
                                                 detail:@"This build has no engine linked in, so there is no x86-64 translation to test."]];
        [c addArrangedSubview:card];
        return;
    }
    NSString* stage = _selfTestRunning ? nil : [VIaEngineBridge selfTestInterruptedStage];
    NSString* report = _selfTestReport ?: [VIaEngineBridge selfTestLastReport];
    if (_selfTestRunning) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Running"
                                                 detail:@"Real x86-64 code is being translated and run. This takes a few seconds."]];
    } else if (stage) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusBad
                                                   text:@"The last run ended the app"
                                                 detail:[NSString stringWithFormat:@"It was in this step: %@. iOS ends an app that uses executable memory it was not given; start the app through a JIT-enabling tool and run it again.", stage]]];
    } else if (report) {
        NSString* line = via::app::self_test_result_line(report) ?: @"the report has no result line";
        [card.stack addArrangedSubview:[VIaRows status:via::app::self_test_passed(report) ? VIaStatusOK : VIaStatusBad
                                                   text:[@"Last run: " stringByAppendingString:line]
                                                 detail:nil]];
    } else {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Not run yet"
                                                 detail:@"Runs a few hundred bytes of x86-64 machine code through the engine's translator (FEXCore) inside this app, and checks the results and the speed."]];
    }
    VIaGradientButton* run = [VIaGradientButton buttonWithTitle:_selfTestRunning ? @"Running" : (stage ? @"Run it again" : @"Run engine self-test")
                                                         symbol:@"play.circle"
                                                          style:VIaButtonStylePrimary];
    run.enabled = !_selfTestRunning;
    [run addTarget:self action:@selector(runSelfTestTapped:) forControlEvents:UIControlEventTouchUpInside];
    [card.stack addArrangedSubview:run];
    if (report.length && !_selfTestRunning) {
        UITextView* text = [UITextView new];
        text.editable = NO;
        text.backgroundColor = VIaTheme.background;
        text.textColor = [UIColor colorWithWhite:1 alpha:0.82];
        text.font = [VIaTheme mono:10];
        text.layer.cornerRadius = 12;
        text.textContainerInset = UIEdgeInsetsMake(10, 8, 10, 8);
        text.text = report;
        text.accessibilityIdentifier = @"selftest-report";
        [text.heightAnchor constraintEqualToConstant:300].active = YES;
        [card.stack addArrangedSubview:text];
        VIaGradientButton* copy = [VIaGradientButton buttonWithTitle:@"Copy the self-test report" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary];
        [copy addTarget:self action:@selector(copySelfTestTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:copy];
    }
    [card.stack addArrangedSubview:[VIaRows caption:@"It starts no game and loads no game data. Passing shows that x86-64 code can be translated and run in this app on this device; it does not show that GTA VI runs."]];
    [c addArrangedSubview:card];
}

- (void)runEngineSelfTest {
    if (_selfTestRunning) return;
    _selfTestRunning = YES;
    [VIaLog add:@"Engine self-test started"];
    [self rebuild];
    __weak VIaDiagnosticsViewController* weakSelf = self;
    [VIaEngineBridge runSelfTest:^(NSString* report, int status) {
        NSString* result = via::app::self_test_result_line(report) ?: report;
        if (status == 0) [VIaLog add:@"Engine self-test: %@", result];
        else [VIaLog error:@"Engine self-test ended with status %d: %@", status, result];
        VIaDiagnosticsViewController* strongSelf = weakSelf;
        if (!strongSelf) return;
        strongSelf->_selfTestRunning = NO;
        strongSelf->_selfTestReport = report;
        [strongSelf rebuild];
    }];
}

- (void)runSelfTestTapped:(UIView*)sender {
    [self runEngineSelfTest];
}

- (void)copySelfTestTapped:(UIView*)sender {
    NSString* report = _selfTestReport ?: [VIaEngineBridge selfTestLastReport];
    if (!report.length) return;
    UIPasteboard.generalPasteboard.string = report;
    [VIaLog add:@"Engine self-test report copied to the clipboard"];
}

- (void)logChanged {
    _log.text = [VIaLog text];
    if (_log.text.length) [_log scrollRangeToVisible:NSMakeRange(_log.text.length - 1, 1)];
}

- (void)refreshLive {
    {
        // The engine's state moves while it works (waiting for the debugger, preparing, ready); the page follows it.
        const via::app::JitFacts f = [VIaJit facts];
        if (_jitSignature && ![[self jitSignatureFor:f advice:via::app::advise(f)] isEqualToString:_jitSignature]) {
            [self rebuild];
            return;
        }
    }
    _live[@"App memory"].text = [VIaTheme formatBytes:[VIaDeviceInfo residentMemory]];
    _live[@"Still allowed"].text = [VIaTheme formatBytes:[VIaDeviceInfo availableMemory]];
    UILabel* th = _live[@"Thermal"];
    th.text = [VIaDeviceInfo thermalStateName];
    th.textColor = [VIaDeviceInfo thermalLevel] == 0 ? VIaTheme.ok : VIaTheme.warn;
    _live[@"Low Power Mode"].text = [VIaDeviceInfo lowPowerMode] ? @"on" : @"off";
}

- (NSString*)probeReportText {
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

- (void)copyReportTapped:(UIView*)sender {
    NSString* report = [self probeReportText];
    UIPasteboard.generalPasteboard.string = report;
    [VIaLog add:@"Report copied to the clipboard"];
}

- (void)forgetExecuteTapped:(UIView*)sender {
    via::app::reset_execute_results(ProbeStateDir().UTF8String);
    [VIaLog add:@"Stored execute-test results forgotten"];
    [self rebuild];
}

- (void)runExecuteTapped:(UIView*)sender {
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

- (void)shareTapped:(UIView*)sender {
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ [VIaLog text] ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}
@end
