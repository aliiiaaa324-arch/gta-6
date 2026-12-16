#import "DiagnosticsViewController.h"

#import "Components.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "GameFolder.h"
#import "LogBuffer.h"
#import "Theme.h"

@implementation VIaDiagnosticsViewController {
    NSTimer* _timer;
    UITextView* _log;
    NSMutableDictionary<NSString*, UILabel*>* _live;
}

- (void)viewDidLoad {
    [super viewDidLoad];
    [VIaLog add:@"Device tab opened"];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(logChanged) name:VIaLogDidChange object:nil];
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

    // ---- readiness
    VIaCardView* ready = [[VIaCardView alloc] initWithTitle:@"Readiness" symbol:@"checklist"];
    const BOOL linked = [VIaEngineBridge state] == VIaEngineStateLinked;
    const BOOL jit = [VIaEngineBridge jitAvailable];
    const uint64_t phys = [VIaDeviceInfo physicalMemory];
    const uint64_t free = [VIaDeviceInfo freeDiskBytes];
    [ready.stack addArrangedSubview:[VIaRows status:linked ? VIaStatusOK : VIaStatusBad
                                               text:linked ? @"Engine is part of this build" : @"Engine is not part of this build"
                                             detail:linked ? nil : @"The host is still being ported to iOS (gta6rt_host_ios_main is not linked)."]];
    [ready.stack addArrangedSubview:[VIaRows status:jit ? VIaStatusOK : VIaStatusBad
                                               text:jit ? @"JIT is enabled" : @"JIT is off for this process"
                                             detail:jit ? nil : @"x86-64 translation needs executable memory: launch through a JIT-enabling tool (a debugger must be attached)."]];
    [ready.stack addArrangedSubview:[VIaRows status:phys >= (7ull << 30) ? VIaStatusOK : VIaStatusWarn
                                               text:[NSString stringWithFormat:@"%.0f GB of memory", phys / 1e9]
                                             detail:@"The title needs far more than the default per-app limit; the app asks for the increased-memory-limit entitlement."]];
    [ready.stack addArrangedSubview:[VIaRows status:free >= via::app::kRequiredFreeBytes ? VIaStatusOK : VIaStatusWarn
                                               text:[NSString stringWithFormat:@"%@ free storage", [VIaTheme formatBytes:free]]
                                             detail:[NSString stringWithFormat:@"%.0f GiB are needed next to the game for caches and translated shaders.", via::app::kRequiredFreeBytes / double(1ull << 30)]]];
    NSString* vkSummary = nil;
    const BOOL vkOK = [VIaDeviceInfo probeVulkanDriver:&vkSummary];
    [ready.stack addArrangedSubview:[VIaRows status:vkOK ? VIaStatusOK : VIaStatusWarn
                                               text:vkOK ? @"Vulkan-to-Metal layer loads" : @"Vulkan-to-Metal layer not available"
                                             detail:vkSummary]];
    [ready.stack addArrangedSubview:[VIaRows status:VIaStatusOK
                                               text:[NSString stringWithFormat:@"GPU: %@", [VIaDeviceInfo metalDeviceName]]
                                             detail:[NSString stringWithFormat:@"GPU memory in use right now: %@. GPU and CPU memory share the same pool on iPhone.", [VIaTheme formatBytes:[VIaDeviceInfo gpuAllocatedBytes]]]]];
    [c addArrangedSubview:ready];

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

- (void)shareTapped:(UIView*)sender {
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ [VIaLog text] ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}
@end
