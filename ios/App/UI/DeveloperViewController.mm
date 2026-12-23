#import "DeveloperViewController.h"

#import "Components.h"
#import "DeveloperMode.h"
#import "DeviceInfo.h"
#import "DeviceFacts.h"
#import "EngineBridge.h"
#import "LogBuffer.h"
#import "Settings.h"
#import "Theme.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace dev = via::app::dev;
using via::app::ns_of;
using via::app::std_of;

static VIaStatus StatusFor(dev::Verdict v) {
    switch (v) {
        case dev::Verdict::Pass: return VIaStatusOK;
        case dev::Verdict::Fail: return VIaStatusBad;
        case dev::Verdict::Skip:
        case dev::Verdict::Info: break;
    }
    return VIaStatusInfo;
}

// The text of a row: what the check found, in a line, and for a failure the lines that say why (the report has all of it).
static NSString* DetailFor(const dev::Outcome& o) {
    NSMutableString* s = [NSMutableString stringWithFormat:@"%@  ·  %@", ns_of(dev::verdict_name(o.verdict)), ns_of(dev::first_line(o.detail))];
    if (o.millis >= 1) [s appendFormat:@"  ·  %.0f ms", o.millis];
    if (o.verdict == dev::Verdict::Fail) {
        NSArray<NSString*>* lines = [ns_of(o.detail) componentsSeparatedByString:@"\n"];
        for (NSUInteger i = 1; i < lines.count && i <= 6; ++i)
            if (lines[i].length) [s appendFormat:@"\n%@", lines[i]];
    }
    return s;
}

static NSString* UtcNow() {
    NSDateFormatter* f = [NSDateFormatter new];
    f.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    f.timeZone = [NSTimeZone timeZoneForSecondsFromGMT:0];
    f.dateFormat = @"yyyy-MM-dd HH:mm:ss";
    return [f stringFromDate:[NSDate date]];
}

// What the projects the user asked about are, and what this build does with each.
struct DevProject {
    VIaStatus status;
    NSString* name;
    NSString* detail;
};
static const std::vector<DevProject>& DevProjects() {
    static const std::vector<DevProject> projects = {
        {VIaStatusOK, @"MetalFX spatial upscaling",
         @"Asked of this phone and timed in the \"MetalFX upscaling\" check. It joins the game path when the engine draws a frame."},
        {VIaStatusWarn, @"MetalFX temporal upscaling",
         @"Support is asked in the same check. It needs depth, motion vectors and jitter from drawn frames, which do not exist yet."},
        {VIaStatusWarn, @"MetalFX frame interpolation",
         @"Only its presence is asked. It needs the temporal scaler first and doubles the rate of a renderer that already runs; it does not turn a slow one into 30 fps."},
        {VIaStatusOK, @"FEXCore",
         @"The CPU translator, part of this app. The \"x86-64 code through FEXCore\" check runs it on this phone."},
        {VIaStatusInfo, @"SPIRV-Tools",
         @"Used on the computer that translates the shaders (tools/ios/build_shader_corpus.py), not on the phone."},
        {VIaStatusInfo, @"Apple Game Porting Toolkit",
         @"A Mac tool (Wine and D3DMetal). Nothing of it can go into an iPhone app; the port uses FEXCore and Vulkan on Metal."},
        {VIaStatusInfo, @"meshoptimizer",
         @"An asset build tool. The title's meshes are in its own packages, so there is nothing here for it to optimise."},
        {VIaStatusInfo, @"ARM ASTC encoder",
         @"Both target phones read BC textures natively, and BC7 to ASTC 4x4 keeps 8 bits per texel: no memory saved, some quality lost."},
        {VIaStatusInfo, @"DXC",
         @"The title ships GPU machine code, not HLSL, so there is no source for DXC to compile."},
    };
    return projects;
}

@implementation VIaDeveloperViewController {
    VIaGameFactsBlock _gameFacts;
    std::vector<dev::Case> _cases;                 // every check, in the order the screen shows them
    std::map<std::string, dev::Outcome> _results;  // the latest outcome of each check by id (main queue only)
    std::set<std::string> _waiting;                // checks of the run in progress that have not started
    std::vector<std::string> _ended;               // checks that ended the app in an earlier run (not asked while a check runs: its mark is not an ending)
    std::string _current;                          // the check that is running
    size_t _done, _total;                          // progress of the run in progress
    std::shared_ptr<std::atomic<bool>> _cancel;    // set by "Stop": the suite stops before the next check
    BOOL _running;
    BOOL _ranHere;                                 // a run was made in this launch (otherwise the results are those of an earlier launch)
    NSString* _finishedAt;                         // UTC time of the last run's end
    double _tookSeconds;
    NSString* _runNote;                            // what the last run covered ("all 18 checks", "2 checks that ended the app earlier")
    void (^_onFinished)(void);                     // called once when the run in progress ends
}

- (instancetype)initWithGameFacts:(VIaGameFactsBlock)gameFacts {
    if ((self = [super initWithNibName:nil bundle:nil])) {
        _gameFacts = [gameFacts copy];
        __weak VIaDeveloperViewController* weakSelf = self;
        _cases = VIaDeviceCases(_gameFacts, ^UIWindow* { return weakSelf.view.window; });
        NSAssert(dev::validate_cases(_cases).empty(), @"the developer checks are not a valid list: %@", ns_of(dev::validate_cases(_cases)));
    }
    return self;
}

- (std::string)stateDir { return std_of([VIaEngineBridge selfTestStateDir]); }

- (void)viewDidLoad {
    [super viewDidLoad];
    [VIaLog add:@"Developer page opened"];
    // The page covers the tabs, so it has its own way out.
    UIButton* close = [UIButton buttonWithType:UIButtonTypeSystem];
    [close setImage:[UIImage systemImageNamed:@"xmark.circle.fill"
                           withConfiguration:[UIImageSymbolConfiguration configurationWithPointSize:28 weight:UIImageSymbolWeightRegular]]
           forState:UIControlStateNormal];
    close.tintColor = VIaTheme.textSecondary;
    close.accessibilityLabel = @"Close";
    close.accessibilityIdentifier = @"developer-close";
    close.translatesAutoresizingMaskIntoConstraints = NO;
    [close addTarget:self action:@selector(closeTapped:) forControlEvents:UIControlEventTouchUpInside];
    [self.view addSubview:close];
    UILayoutGuide* g = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [close.topAnchor constraintEqualToAnchor:g.topAnchor constant:16],
        [close.trailingAnchor constraintEqualToAnchor:g.trailingAnchor constant:-18],
        [close.widthAnchor constraintEqualToConstant:40],
        [close.heightAnchor constraintEqualToConstant:40],
    ]];
}

- (void)viewWillAppear:(BOOL)animated {
    [super viewWillAppear:animated];
    if (!_running && _results.empty()) {
        // The results of the last run of an earlier launch, so that a run the app did not survive still shows how far it got.
        for (const dev::Outcome& o : dev::load_partial([self stateDir])) _results[o.id] = o;
    }
    [self rebuild];
}

#pragma mark - page

// The outcomes that exist, in the order of the screen.
- (std::vector<dev::Outcome>)shownOutcomes {
    std::vector<dev::Outcome> shown;
    for (const dev::Case& k : _cases) {
        const auto it = _results.find(k.id);
        if (it != _results.end()) shown.push_back(it->second);
    }
    return shown;
}

- (void)rebuild {
    [self resetContentWithTitle:@"Developer" subtitle:@"Checks that run on this phone, not logic tests" logo:NO];
    UIStackView* c = self.content;
    if (!_running) _ended = dev::ended_cases([self stateDir]);

    // ---- the checks
    VIaCardView* card = [[VIaCardView alloc] initWithTitle:@"Internal tests" symbol:@"checkmark.shield"];
    const std::vector<dev::Outcome> shown = [self shownOutcomes];
    const dev::Counts counts = dev::count(shown);
    if (_running) {
        NSString* title = @"";
        for (const dev::Case& k : _cases)
            if (k.id == _current) title = ns_of(k.title);
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:[NSString stringWithFormat:@"Running: %@ (%zu of %zu)", title, _done + 1 > _total ? _total : _done + 1, _total]
                                                 detail:@"Each check is marked before it starts. If iOS ends the app in the middle of one, the next launch reports that check as the one that ended the app."]];
    } else if (shown.empty()) {
        [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo
                                                   text:@"Not run yet"
                                                 detail:[NSString stringWithFormat:@"%zu checks ask this phone: the GPU, storage, archives, signature, code memory, frame pacing. None of them starts the game.", _cases.size()]]];
    } else {
        VIaStatus st = counts.fail ? VIaStatusBad : counts.pass ? VIaStatusOK : VIaStatusInfo;
        NSString* when = _ranHere ? [NSString stringWithFormat:@"Finished %@ UTC, %@, took %.1f s.", _finishedAt ?: @"", _runNote ?: @"", _tookSeconds]
                                  : @"Results of the last run, from an earlier launch.";
        [card.stack addArrangedSubview:[VIaRows status:st text:ns_of(dev::format_counts(counts)) detail:when]];
    }
    VIaGradientButton* run = [VIaGradientButton buttonWithTitle:_running ? @"Running" : @"Run all tests" symbol:@"play.circle" style:VIaButtonStylePrimary];
    run.enabled = !_running;
    run.accessibilityIdentifier = @"devtests-run";
    [run addTarget:self action:@selector(runAllTapped:) forControlEvents:UIControlEventTouchUpInside];
    [card.stack addArrangedSubview:run];
    if (_running) {
        VIaGradientButton* stop = [VIaGradientButton buttonWithTitle:@"Stop after this check" symbol:@"stop.circle" style:VIaButtonStyleSecondary];
        [stop addTarget:self action:@selector(stopTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:stop];
    }
    [card.stack addArrangedSubview:[VIaRows separator]];
    std::string group;
    for (const dev::Case& k : _cases) {
        if (k.group != group) {
            group = k.group;
            UILabel* g = [VIaRows caption:[ns_of(group) uppercaseString]];
            g.font = [VIaTheme font:11 weight:UIFontWeightBold];
            [card.stack addArrangedSubview:g];
        }
        const auto it = _results.find(k.id);
        if (it != _results.end()) {
            [card.stack addArrangedSubview:[VIaRows status:StatusFor(it->second.verdict) text:ns_of(k.title) detail:DetailFor(it->second)]];
        } else if (_running && k.id == _current) {
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:ns_of(k.title) detail:@"running"]];
        } else if (_running && _waiting.count(k.id)) {
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:ns_of(k.title) detail:@"waiting"]];
        } else {
            [card.stack addArrangedSubview:[VIaRows status:VIaStatusInfo text:ns_of(k.title) detail:@"not run yet"]];
        }
    }
    if (!_running && !shown.empty()) {
        VIaGradientButton* copy = [VIaGradientButton buttonWithTitle:@"Copy the report" symbol:@"doc.on.doc" style:VIaButtonStyleSecondary];
        [copy addTarget:self action:@selector(copyReportTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:copy];
        VIaGradientButton* share = [VIaGradientButton buttonWithTitle:@"Share the report" symbol:@"square.and.arrow.up" style:VIaButtonStyleSecondary];
        [share addTarget:self action:@selector(shareReportTapped:) forControlEvents:UIControlEventTouchUpInside];
        [card.stack addArrangedSubview:share];
    }
    [card.stack addArrangedSubview:[VIaRows caption:@"A check that cannot run on this build or this device says skip and why; it never reports a pass for something it did not do. The report holds the figures of every check and no game data."]];
    [c addArrangedSubview:card];

    // ---- checks that ended the app
    if (!_ended.empty()) {
        VIaCardView* e = [[VIaCardView alloc] initWithTitle:@"Ended the app" symbol:@"exclamationmark.octagon"];
        for (const std::string& check : _ended) {
            NSString* title = ns_of(check);
            for (const dev::Case& k : _cases)
                if (k.id == check) title = ns_of(k.title);
            [e.stack addArrangedSubview:[VIaRows status:VIaStatusBad
                                                   text:title
                                                 detail:@"The app ended while this check was running (a crash, or iOS closed it). It is not run again by itself."]];
        }
        VIaGradientButton* again = [VIaGradientButton buttonWithTitle:@"Try them once more" symbol:@"arrow.clockwise" style:VIaButtonStyleSecondary];
        again.enabled = !_running;
        [again addTarget:self action:@selector(retryEndedTapped:) forControlEvents:UIControlEventTouchUpInside];
        [e.stack addArrangedSubview:again];
        VIaGradientButton* forget = [VIaGradientButton buttonWithTitle:@"Forget them" symbol:@"trash" style:VIaButtonStyleSecondary];
        forget.enabled = !_running;
        [forget addTarget:self action:@selector(forgetEndedTapped:) forControlEvents:UIControlEventTouchUpInside];
        [e.stack addArrangedSubview:forget];
        [e.stack addArrangedSubview:[VIaRows caption:@"A check that ends the app every time stays out of the suite, so that it cannot lock you out of the other tests."]];
        [c addArrangedSubview:e];
    }

    // ---- frame rate
    VIaCardView* fps = [[VIaCardView alloc] initWithTitle:@"Frame rate" symbol:@"speedometer"];
    [fps.stack addArrangedSubview:[VIaRows key:@"Target" value:[NSString stringWithFormat:@"%ld fps", (long)VIaSettings.shared.targetFPS]]];
    [fps.stack addArrangedSubview:[VIaRows key:@"Screen" value:[VIaDeviceInfo screenDescription]]];
    [fps.stack addArrangedSubview:[VIaRows caption:@"The setting is stored (30 by default) and handed to the engine as PORTBETA_TARGET_FPS, which the frame pacer reads as an upper limit (tested on a manual clock, never with a title): the title still picks its own interval (33,333 microseconds, which is 30 fps, in the one measured run) and keeps a longer one. The pacing check measures whether this phone's display path holds 30 fps; it does not measure the game, which draws no frame yet because the translated shaders are missing."]];
    [c addArrangedSubview:fps];

    // ---- the quality and speed projects
    VIaCardView* proj = [[VIaCardView alloc] initWithTitle:@"Quality and speed projects" symbol:@"sparkles"];
    for (const DevProject& p : DevProjects()) [proj.stack addArrangedSubview:[VIaRows status:p.status text:p.name detail:p.detail]];
    [proj.stack addArrangedSubview:[VIaRows caption:@"Green: used here. Orange: planned, waiting for drawn frames. Grey: not used, with the reason."]];
    [c addArrangedSubview:proj];

    // ---- the switch
    VIaCardView* opt = [[VIaCardView alloc] initWithTitle:@"Developer options" symbol:@"hammer"];
    [opt.stack addArrangedSubview:[VIaRows caption:@"This page is hidden from players: only the developer code turns it on, with seven taps on the title of the Library page. The same seven taps turn it off, no code needed."]];
    VIaGradientButton* hide = [VIaGradientButton buttonWithTitle:@"Hide developer options" symbol:@"eye.slash" style:VIaButtonStyleSecondary];
    [hide addTarget:self action:@selector(hideTapped:) forControlEvents:UIControlEventTouchUpInside];
    [opt.stack addArrangedSubview:hide];
    [c addArrangedSubview:opt];
}

#pragma mark - running

- (void)runAllTestsThen:(void (^)(void))done {
    [self loadViewIfNeeded];
    if (_running) {
        // A run is already going: `done` waits for it instead of being dropped.
        void (^previous)(void) = _onFinished;
        _onFinished = [^{
            if (previous) previous();
            if (done) done();
        } copy];
        return;
    }
    _onFinished = [done copy];
    [self startRun:_cases retryEnded:NO note:[NSString stringWithFormat:@"all %zu checks", _cases.size()]];
}

- (void)startRun:(std::vector<dev::Case>)cases retryEnded:(BOOL)retry note:(NSString*)note {
    if (_running || cases.empty()) return;
    _running = YES;
    _ranHere = YES;
    _runNote = note;
    _done = 0;
    _total = cases.size();
    _current.clear();
    _waiting.clear();
    for (const dev::Case& k : cases) {
        _waiting.insert(k.id);
        _results.erase(k.id);
    }
    _cancel = std::make_shared<std::atomic<bool>>(false);
    [VIaLog add:@"Developer tests started (%@)", note];
    [self rebuild];

    __weak VIaDeveloperViewController* weakSelf = self;
    std::shared_ptr<std::atomic<bool>> cancel = _cancel;
    dev::RunOptions options;
    options.state_dir = [self stateDir];
    options.retry_ended = retry;
    options.before = [weakSelf](size_t index, size_t total, const dev::Case& k) {
        const std::string check = k.id;
        dispatch_async(dispatch_get_main_queue(), ^{
            VIaDeveloperViewController* s = weakSelf;
            if (!s) return;
            s->_current = check;
            s->_done = index;
            s->_total = total;
            s->_waiting.erase(check);
            [s rebuild];
        });
    };
    options.after = [weakSelf](size_t, const dev::Outcome& o) {
        const dev::Outcome copy = o;
        dispatch_async(dispatch_get_main_queue(), ^{
            VIaDeveloperViewController* s = weakSelf;
            if (!s) return;
            s->_results[copy.id] = copy;
            s->_done += 1;
            [s rebuild];
        });
    };
    options.cancelled = [cancel] { return cancel->load(); };
    const CFAbsoluteTime started = CFAbsoluteTimeGetCurrent();
    // A check can wait for work on the main queue (UIKit), so the suite runs anywhere but there.
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const std::vector<dev::Outcome> outcomes = dev::run_suite(cases, options);
        dispatch_async(dispatch_get_main_queue(), ^{
            VIaDeveloperViewController* s = weakSelf;
            if (!s) return;
            s->_running = NO;
            s->_current.clear();
            s->_waiting.clear();
            s->_finishedAt = UtcNow();
            s->_tookSeconds = CFAbsoluteTimeGetCurrent() - started;
            const dev::Counts counts = dev::count(outcomes);
            [VIaLog add:@"Developer tests finished: %@", ns_of(dev::format_counts(counts))];
            for (const auto& o : outcomes)
                if (o.verdict == dev::Verdict::Fail || o.ended_app) [VIaLog error:@"Check %@: %@", ns_of(o.title), ns_of(o.detail)];
            dev::store_report([s stateDir], std_of([s reportText]));
            [s rebuild];
            void (^finished)(void) = s->_onFinished;
            s->_onFinished = nil;
            if (finished) finished();
        });
    });
}

- (void)runAllTapped:(UIView*)sender {
    [self runAllTestsThen:nil];
}

- (void)closeTapped:(UIView*)sender {
    [self dismissViewControllerAnimated:YES completion:nil];
}

- (void)stopTapped:(UIView*)sender {
    if (_cancel) _cancel->store(true);
    [VIaLog add:@"Developer tests: stop requested"];
}

- (void)retryEndedTapped:(UIView*)sender {
    const std::vector<std::string> ended = dev::ended_cases([self stateDir]);
    std::vector<dev::Case> retry;
    for (const dev::Case& k : _cases)
        if (std::find(ended.begin(), ended.end(), k.id) != ended.end()) retry.push_back(k);
    [self startRun:retry retryEnded:YES note:[NSString stringWithFormat:@"%zu check%@ that ended the app earlier", retry.size(), retry.size() == 1 ? @"" : @"s"]];
}

- (void)forgetEndedTapped:(UIView*)sender {
    dev::forget_ended([self stateDir]);
    [VIaLog add:@"Developer tests: the list of checks that ended the app was cleared"];
    [self rebuild];
}

- (void)hideTapped:(UIView*)sender {
    [VIaDeveloperMode setEnabled:NO];
    [self dismissViewControllerAnimated:YES completion:nil];
}

#pragma mark - the report

- (NSString*)reportText {
    NSString* app = NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"] ?: @"?";
    NSString* build = NSBundle.mainBundle.infoDictionary[@"CFBundleVersion"] ?: @"?";
    const via::app::PhoneMatch phone = via::app::this_phone();
    NSMutableString* header = [NSMutableString new];
    [header appendString:@"GTA VI Port developer report\n"];
    [header appendFormat:@"app %@ (%@)  ·  engine %@\n", app, build, [VIaEngineBridge state] == VIaEngineStateLinked ? @"linked" : @"not linked"];
    [header appendFormat:@"model %@ (%@)  ·  iOS %@  ·  %@\n", [VIaDeviceInfo modelIdentifier], ns_of(phone.name), [VIaDeviceInfo systemVersion],
                         [VIaDeviceInfo isSimulator] ? @"SIMULATOR, not a phone" : @"a phone"];
    [header appendFormat:@"report made (UTC) %@  ·  %@\n", UtcNow(), _ranHere ? (_runNote ?: @"") : @"results of the last run of an earlier launch"];
    return ns_of(dev::format_report(std_of(header), [self shownOutcomes], dev::ended_cases([self stateDir])));
}

- (void)copyReportTapped:(UIView*)sender {
    UIPasteboard.generalPasteboard.string = [self reportText];
    [VIaLog add:@"Developer report copied to the clipboard"];
}

- (void)shareReportTapped:(UIView*)sender {
    NSString* path = [NSTemporaryDirectory() stringByAppendingPathComponent:@"GTA-VI-Port-developer-report.txt"];
    NSError* error = nil;
    if (![[self reportText] writeToFile:path atomically:YES encoding:NSUTF8StringEncoding error:&error]) {
        [VIaLog error:@"Developer report could not be written: %@", error.localizedDescription];
        return;
    }
    UIActivityViewController* a = [[UIActivityViewController alloc] initWithActivityItems:@[ [NSURL fileURLWithPath:path] ] applicationActivities:nil];
    a.popoverPresentationController.sourceView = sender;
    [self presentViewController:a animated:YES completion:nil];
}

@end
