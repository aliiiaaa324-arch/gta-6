#import "Setup.h"

#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "JitBridge.h"
#import "LogBuffer.h"
#import "Shaders.h"

NSNotificationName const VIaSetupDidChange = @"VIaSetupDidChange";

static NSString* const kKnownWithout = @"via.playsWithout";  // the warning about sound or films that the person has read

using via::app::ArenaState;
using via::app::Check;
using via::app::EngineTest;
using via::app::ns_of;
using via::app::std_of;

VIaStatus VIaStatusOf(Check::State state) {
    switch (state) {
        case Check::State::Fine: return VIaStatusOK;
        case Check::State::ToDo: return VIaStatusWarn;
        case Check::State::Problem: return VIaStatusBad;
        case Check::State::Advice:
        case Check::State::Working: break;
    }
    return VIaStatusInfo;
}

@implementation VIaSetup {
    NSString* _jitNote;            // why the last press came to nothing
    void (^_jitDone)(BOOL);        // of the newest press; the engine waits for the debugger once, however often it is pressed
    NSDate* _jitWorkingSince;
    NSString* _testEndedIn;        // the step in which a test ended the app
    std::vector<via::app::SigningRow> _signing;
    uint64_t _freeBytes;
    NSUInteger _walk;              // names the present walk to the game, so that an answer to an earlier one is not taken for its own
}

+ (instancetype)shared {
    static VIaSetup* setup;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ setup = [VIaSetup new]; });
    return setup;
}

- (instancetype)init {
    if ((self = [super init])) {
        _testReport = [VIaEngineBridge selfTestLastReport];
        _testEndedIn = [VIaEngineBridge selfTestInterruptedStage];
        _signing = via::app::evaluate_signing(via::app::signing_facts_of_this_install(), [VIaDeviceInfo isSimulator]);
        _freeBytes = [VIaDeviceInfo freeDiskBytes];
        for (NSNotificationName name in @[ VIaGameDidChange, VIaShadersDidChange ])
            [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(changed) name:name object:nil];
    }
    return self;
}

- (void)changed { [NSNotificationCenter.defaultCenter postNotificationName:VIaSetupDidChange object:nil]; }

- (void)readAgain {
    _freeBytes = [VIaDeviceInfo freeDiskBytes];
    [VIaGame.shared lookAgain];
    [self changed];
}

- (std::vector<Check>)checks {
    via::app::SetupFacts f;
    VIaGame* game = VIaGame.shared;
    f.have_game = game.name != nil;
    f.unpack_unfinished = game.unpackUnfinished;
    f.game = [game scan];
    f.files = [game files];
    f.shaders = [VIaShaders.shared state];
    f.textures = [VIaShaders.shared textures];
    f.jit = [VIaJit facts];
    f.jit_note = std_of(_jitNote);
    if (f.jit.arena != ArenaState::Working) _jitWorkingSince = nil;
    else if (!_jitWorkingSince) _jitWorkingSince = [NSDate date];
    f.jit_seconds = -_jitWorkingSince.timeIntervalSinceNow;
    if (_testing) f.test = EngineTest::Running;
    else if (_testEndedIn) f.test = EngineTest::EndedTheApp, f.test_note = std_of(_testEndedIn);
    else if (_testReport) {
        f.test = via::app::self_test_passed(_testReport) ? EngineTest::Passed : EngineTest::Failed;
        f.test_note = std_of(via::app::self_test_result_line(_testReport) ?: @"The report has no result line.");
    }
    f.signing = _signing;
    f.may_hold_bytes = via::app::may_hold_bytes();
    f.free_bytes = _freeBytes;
    f.low_power = [VIaDeviceInfo lowPowerMode];
    f.heat = static_cast<int>([VIaDeviceInfo thermalLevel]);
    return via::app::setup_checks(f);
}

#pragma mark - fixes

- (void)fix:(Check::Fix)fix from:(UIViewController*)page {
    [self fix:fix from:page done:^(BOOL) {}];
}

- (void)fix:(Check::Fix)fix from:(UIViewController*)page done:(void (^)(BOOL ok))done {
    switch (fix) {
        case Check::Fix::None: return done(NO);
        case Check::Fix::AddGame: return [VIaGame.shared addFrom:page done:done];
        case Check::Fix::FinishUnpacking: return [VIaGame.shared finishUnpackingFrom:page done:done];
        case Check::Fix::PrepareShaders: return [VIaShaders.shared prepareThen:done];
        case Check::Fix::EnableJit: return [self enableJitThen:done];
        case Check::Fix::TestEngine: return [self testEngineThen:done];
    }
}

- (void)enableJitThen:(void (^)(BOOL))done {
    const via::app::JitFacts f = [VIaJit facts];
    _jitNote = nil;
    _jitDone = [done copy];
    if (![VIaJit busy]) [VIaJit prepare:^(NSString* error) { [self jitEnded:error]; }];
    if (!f.simulator && !f.attached) [self openStikDebug];
    [self changed];
}

- (void)jitThen:(void (^)(NSString*))done {
    if ([VIaEngineBridge jitAvailable]) return done(nil);
    [self enableJitThen:^(BOOL ok) {
        NSString* error = ok ? nil : self->_jitNote ?: @"JIT did not come on.";
        [self whenActive:^{ done(error); }];
    }];
}

- (void)jitEnded:(NSString*)error {
    _jitNote = error;
    void (^done)(BOOL) = _jitDone;
    _jitDone = nil;
    [self changed];
    if (done) done(error == nil);
}

- (void)openStikDebug {
    [VIaJit openStikDebug:^(BOOL opened) {
        if (!opened) [self jitEnded:@"StikDebug did not open. Install it, then in its settings use Pair a Device and Set Up Loopback VPN (from iOS 27 on no computer is needed for that), and try again."];
    }];
}

- (void)testEngineThen:(void (^)(BOOL))done {
    if (_testing || VIaEngineBridge.running) return;
    _testing = YES;
    _testEndedIn = nil;
    [VIaLog add:@"Engine self-test started"];
    [self changed];
    [VIaEngineBridge runSelfTest:^(NSString* report, int status) {
        NSString* result = via::app::self_test_result_line(report) ?: report;
        if (status == 0) [VIaLog add:@"Engine self-test: %@", result];
        else [VIaLog error:@"Engine self-test ended with status %d: %@", status, result];
        self->_testing = NO;
        self->_testReport = report;
        [self changed];
        done(status == 0);
    }];
}

#pragma mark - to the game

- (void)goFrom:(UIViewController*)page {
    if (_going) [self stop];
    else [self stepFrom:page after:Check::Fix::None];
}

- (void)stop {
    ++_walk;
    _going = NO;
    [self changed];
}

- (void)stepFrom:(UIViewController*)page after:(Check::Fix)last {
    const std::vector<Check> checks = [self checks];
    const via::app::PlayStep step = via::app::play_step(checks);
    if (step.starts_game) {
        _going = YES;
        const NSUInteger walk = ++_walk;
        [self changed];
        [VIaGame.shared checkFilesThen:^{
            if (walk != self->_walk) return;
            [self stop];
            [self play:page after:last];
        }];
        return;
    }
    const Check::Fix what = step.waits_for == "jit" ? Check::Fix::EnableJit : !step.waits_for.empty() ? Check::Fix::PrepareShaders : step.fix;
    if (what == Check::Fix::None || what == last) return [self stop];
    _going = YES;
    const NSUInteger walk = ++_walk;
    __weak UIViewController* weakPage = page;
    void (^next)(BOOL) = ^(BOOL ok) {
        if (walk != self->_walk) return;
        if (!ok) return [self stop];
        [self whenActive:^{
            if (walk == self->_walk && weakPage) [self stepFrom:weakPage after:what];
        }];
    };
    if (step.waits_for == "jit") _jitDone = next;
    else [self fix:what from:page done:next];
    [self changed];
}

- (void)play:(UIViewController*)page after:(Check::Fix)last {
    const via::app::PlayStep step = via::app::play_step([self checks]);
    if (!step.starts_game) return;
    // Only the sound or the films: told once, until something else is wrong.
    if (step.light && [ns_of(step.warning) isEqualToString:[NSUserDefaults.standardUserDefaults stringForKey:kKnownWithout]]) [VIaGame.shared playFrom:page];
    else if (!step.warning.empty()) [self warn:step from:page];
    else if (last == Check::Fix::None || step.detail.empty()) [VIaGame.shared playFrom:page];
}

// The person's game and their choice: the start is not refused.
- (void)warn:(const via::app::PlayStep&)step from:(UIViewController*)page {
    NSString* text = ns_of(step.warning);
    const BOOL light = step.light;
    UIAlertController* a = [UIAlertController alertControllerWithTitle:light ? @"You can play, but not all is there" : @"Something is wrong with the game's files" message:text preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:light ? @"Play" : @"Play anyway" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        if (light) [NSUserDefaults.standardUserDefaults setObject:text forKey:kKnownWithout];
        [VIaGame.shared playFrom:page];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Add game files" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [VIaGame.shared addFrom:page done:^(BOOL) { [self changed]; }];
    }]];
    [a addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [page presentViewController:a animated:YES completion:nil];
}

// The code memory gets ready while StikDebug is still on the screen, and iOS lets no app draw in the background.
- (void)whenActive:(dispatch_block_t)block {
    if (UIApplication.sharedApplication.applicationState == UIApplicationStateActive) return block();
    __block id seen = [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue
                                                                  usingBlock:^(NSNotification*) {
        [NSNotificationCenter.defaultCenter removeObserver:seen];
        seen = nil;
        block();
    }];
}

@end
