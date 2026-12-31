#import "Shaders.h"

#import <UIKit/UIKit.h>

#include <dlfcn.h>
#include <sys/stat.h>

#include <atomic>
#include <memory>

#import "CodeDesk.h"
#import "DeveloperMode.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "Game.h"
#import "LogBuffer.h"

#include "PythonHost.h"
#include "ShaderMaker.h"

NSNotificationName const VIaShadersDidChange = @"VIaShadersDidChange";

using via::app::ns_of;
using via::app::OwnShaders;
using via::app::OwnTextures;
using via::app::Scan;
using via::app::std_of;

static NSString* const kPausedKey = @"via.shadersPaused";
static NSString* const kPython = @"python/lib/python3.13";  // in the bundle (tools/ios/bundle_python.py)
static const int kWorkersInGame = 4;                        // each takes about 60 MiB and most of a processor core

static NSString* Folder(NSSearchPathDirectory place, NSString* name) {
    NSString* path = [NSSearchPathForDirectoriesInDomains(place, NSUserDomainMask, YES).firstObject stringByAppendingPathComponent:name];
    [NSFileManager.defaultManager createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:nil];
    return path;
}

// Of a message of Python: the lines below tell the way there.
static std::string FirstLine(const std::string& text) { return text.substr(0, text.find('\n')); }

static NSString* Shaders(int n) { return [NSString stringWithFormat:@"%d shader%@", n, n == 1 ? @"" : @"s"]; }

std::string VIaStartPython() {
    if (!dlsym(RTLD_DEFAULT, "Py_InitializeFromConfig")) return "its Python framework is missing, so the tool that signed the app has to keep the frameworks";
    NSBundle* bundle = NSBundle.mainBundle;
    NSString* library = [bundle.bundlePath stringByAppendingPathComponent:kPython];
    via::PythonSetup setup;
    setup.paths = {std_of(library), std_of([library stringByAppendingPathComponent:@"lib-dynload"]), std_of([bundle.bundlePath stringByAppendingPathComponent:@"python/tools"])};
    setup.executable = std_of(bundle.executablePath);
    setup.cache = std_of(Folder(NSCachesDirectory, @"PortBeta/pycache"));
    std::string error;
    return via::python_start(setup, error) ? "" : "Python does not start: " + error;
}

// Changes when the files with shaders in them do.
static std::string Stamp(const Scan& game) {
    std::string out;
    for (const std::string& path : {game.package_dir, game.package_dir + "/shaders.rpf", game.executables.front()}) {
        struct stat s = {};
        stat(path.c_str(), &s);
        out += path + "|" + std::to_string(s.st_size) + "|" + std::to_string(s.st_mtimespec.tv_sec) + "\n";
    }
    return out;
}

static void MakeForGame(void* maker, const char* name, gta6rt_shader_made answer, void* to) {
    const via::MadeShader made = static_cast<via::ShaderMaker*>(maker)->make(name);
    answer(to, made.status.c_str(), made.line.c_str(), made.row.c_str(), made.error.c_str());
}

@implementation VIaShaders {
    NSString* _store;
    std::unique_ptr<via::ShaderMaker> _maker;
    dispatch_queue_t _work;             // Python's start, then one game after the other
    dispatch_queue_t _scripts;          // hands them over: beside _work, which a script without an end keeps busy
    std::atomic<NSUInteger> _handing;   // the newest ones
    void (^_said)(NSString*, BOOL);     // hears how it goes with them
    BOOL _trying;                       // until every shader had its other try
    int _triedMade, _triedRefused;      // of those, when it was said last
    BOOL _texturesWait;                 // for the game's end: the scripts were changed while it ran
    std::string _stamp;                 // of the game that is prepared or being prepared; "": none
    std::atomic<NSUInteger> _listing;   // the newest one
    BOOL _preparing;
    OwnShaders::State _state;
    OwnTextures::State _textures;
    std::string _error, _texturesError;
    NSMutableArray<void (^)(BOOL)>* _waiting;
    NSTimer* _watch;
    BOOL _making, _playing, _tight;
    NSDate* _since;                     // the making goes on without a break
    int _madeThen;
    NSString* _codeFolder;              // what the code pages were told last, when, and how many shaders there were
    NSDate* _codeListed;
    int _codeCount;
}

+ (instancetype)shared {
    static VIaShaders* shaders;  // main thread only
    if (!shaders) {
        shaders = [VIaShaders new];
        [shaders look];  // last: whoever hears of it comes back here
    }
    return shaders;
}

- (instancetype)init {
    if (!(self = [super init])) return nil;
    _store = Folder(NSApplicationSupportDirectory, @"PortBeta/shaders");
    [[NSURL fileURLWithPath:_store isDirectory:YES] setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
    _maker = std::make_unique<via::ShaderMaker>(std_of(_store), static_cast<int>([VIaDeviceInfo cpuCores]));
    _work = dispatch_queue_create("via.shaders", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    _scripts = dispatch_queue_create("via.scripts", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    if ([VIaDeveloperMode isDeveloperBuild]) _maker->scripts([VIaCodeDesk.shared scriptTable]);
    _paused = [NSUserDefaults.standardUserDefaults boolForKey:kPausedKey];
    _state = OwnShaders::State::NotListed;
    _waiting = [NSMutableArray new];
    NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
    [center addObserver:self selector:@selector(look) name:VIaGameDidChange object:nil];
    [center addObserver:self selector:@selector(heatChanged) name:NSProcessInfoThermalStateDidChangeNotification object:nil];
    [center addObserver:self selector:@selector(memoryIsTight) name:UIApplicationDidReceiveMemoryWarningNotification object:nil];
    [center addObserver:self selector:@selector(measureAgain) name:UIApplicationDidBecomeActiveNotification object:nil];  // iOS stops the app in the background
    return self;
}

- (void)changed { [NSNotificationCenter.defaultCenter postNotificationName:VIaShadersDidChange object:nil]; }

- (OwnShaders)state {
    const via::MakerStatus now = _maker->status();
    OwnShaders s;
    s.state = _state;
    s.error = FirstLine(_state == OwnShaders::State::Listed ? now.error : _error);
    // The archive takes about three quarters of the time.
    if (_state == OwnShaders::State::Listing) s.part = now.step != "list" ? 0.75 : now.total > 0 ? 0.75 * static_cast<double>(now.done) / static_cast<double>(now.total) : 0;
    s.all = now.shaders, s.made = now.made, s.refused = now.refused, s.making = now.making;
    return s;
}

- (OwnTextures)textures {
    OwnTextures t;
    t.state = _textures;
    t.error = FirstLine(_texturesError);
    const via::MakerStatus now = _maker->status();
    if (now.step == "textures" && now.total > 0) t.part = static_cast<double>(now.done) / static_cast<double>(now.total);
    return t;
}

#pragma mark - the list and the texture profile

- (void)look {
    if (_playing) return;
    VIaGame* game = VIaGame.shared;
    const Scan& scan = [game scan];
    // Without the file that holds them there is nothing to do, and SetupChecks.cpp says so.
    const bool needed = scan.ready() && (scan.brings_shaders() ? !scan.texture_profile : scan.shaders_rpf_bytes != 0);
    const std::string stamp = needed ? Stamp(scan) + (game.unpackUnfinished ? "in part" : "") : "";  // the rest may bring more textures
    if (stamp == _stamp) {
        if (![[self folderFor:scan] ?: @"" isEqualToString:_codeFolder ?: @""]) [self listCode];
        return;
    }
    _stamp = stamp;
    if (needed) [self prepareAgain:NO];
    else [self forget];
}

// `again`: with other scripts, for the same game.
- (void)prepareAgain:(BOOL)again {
    const Scan& game = [VIaGame.shared scan];
    const std::string package = game.package_dir, program = game.executables.front();
    const bool shaders = !game.brings_shaders(), textures = !game.texture_profile && !_playing;  // the engine reads the profile only when it starts
    _texturesWait = _playing;
    const NSUInteger mine = ++_listing;  // ends an earlier one
    const via::Stop stop = [self, mine] { return mine != self->_listing; };
    _preparing = YES;
    _state = shaders ? OwnShaders::State::Listing : OwnShaders::State::NotListed;
    if (textures) _textures = OwnTextures::State::Making;
    else if (!_playing) _textures = OwnTextures::State::None;
    _error.clear();
    _texturesError.clear();
    dispatch_async(_work, ^{
        if (stop()) return;
        NSDate* began = [NSDate date];
        std::string error = VIaStartPython();
        const bool can = error.empty();
        const bool listed = shaders && can && self->_maker->prepare(package, program, stop, error, again);
        if (shaders)
            dispatch_async(dispatch_get_main_queue(), ^{
                if (!stop()) [self listed:listed ? OwnShaders::State::Listed : can ? OwnShaders::State::Failed : OwnShaders::State::CannotMake since:began error:error];
            });
        const bool go = textures && !(shaders && !listed);
        int pools = 0;
        NSDate* then = [NSDate date];
        const bool made = go && can && self->_maker->textures(package, stop, pools, error);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (stop()) return;
            if (go) [self texturesOf:made ? pools : -1 since:then error:error];
            else if (textures) self->_textures = OwnTextures::State::None;
            [self ended:!shaders || listed];
        });
    });
    [self goOn];
    [self changed];
}

- (void)listed:(OwnShaders::State)state since:(NSDate*)began error:(const std::string&)error {
    _state = state;
    _error = error;
    if (state == OwnShaders::State::Listed) {
        const OwnShaders now = [self state];
        [VIaLog add:@"Shaders: listed %d in %.1f s, %d of them are ready", now.all, -began.timeIntervalSinceNow, now.made];
        [self tellRefusals];  // those of earlier days
    } else {
        [VIaLog error:@"The game's shaders are not listed: %@", ns_of(error)];
    }
    [self listCode];
    [self goOn];
    [self changed];
}

// pools: -1 when that failed.
- (void)texturesOf:(int)pools since:(NSDate*)began error:(const std::string&)error {
    _textures = pools < 0 ? OwnTextures::State::Failed : pools ? OwnTextures::State::Ready : OwnTextures::State::None;
    _texturesError = pools < 0 ? error : "";
    if (pools < 0) [VIaLog error:@"The texture profile is not made: %@", ns_of(error)];
    else if (pools) [VIaLog add:@"Textures: the profile of %d pools is ready after %.1f s", pools, -began.timeIntervalSinceNow];
}

- (void)ended:(BOOL)ok {
    _preparing = NO;
    [self goOn];
    NSArray<void (^)(BOOL)>* waiting = _waiting;
    _waiting = [NSMutableArray new];
    [self changed];
    for (void (^done)(BOOL) in waiting) done(ok);
}

- (void)forget {
    ++_listing;
    _state = OwnShaders::State::NotListed;
    _textures = OwnTextures::State::None;
    [self listCode];
    [self ended:NO];
}

- (void)prepareThen:(void (^)(BOOL))done {
    const bool failed = _state == OwnShaders::State::Failed || _textures == OwnTextures::State::Failed;
    if (_stamp.empty() || (!_preparing && !failed)) return done(!_stamp.empty());
    [_waiting addObject:[done copy]];
    if (!_preparing) [self prepareAgain:NO];
}

#pragma mark - other scripts

- (void)useScripts:(void (^)(NSString*, BOOL))said {
    const std::string table = [VIaCodeDesk.shared scriptTable];
    const NSUInteger mine = ++_handing;
    _said = said ?: ^(NSString*, BOOL) {};
    _trying = NO;
    __weak VIaShaders* weak = self;
    dispatch_async(_scripts, ^{
        if (mine != self->_handing) return;
        self->_maker->scripts(table);
        dispatch_async(dispatch_get_main_queue(), ^{
            if (mine != self->_handing) return;
            self->_paused = [NSUserDefaults.standardUserDefaults boolForKey:kPausedKey];  // not for an error any more
            if (self->_stamp.empty()) return [self say:@"In use. There is no game here whose shaders the app makes." ok:YES];
            [self->_waiting addObject:^(BOOL ok) { [weak listedAgain:ok with:mine]; }];
            [self prepareAgain:YES];
        });
    });
}

- (void)say:(NSString*)sentence ok:(BOOL)ok {
    if (ok) [VIaLog add:@"Changed scripts: %@", sentence];
    else [VIaLog warn:@"Changed scripts: %@", sentence];
    _said(sentence, ok);
}

- (void)listedAgain:(BOOL)ok with:(NSUInteger)scripts {
    if (scripts != _handing) return;
    const std::string error = [self state].error;
    if (!ok) return [self say:error.empty() ? @"The game is gone" : ns_of(error) ok:NO];
    const int trying = _maker->status().trying;
    _trying = trying > 0;
    _triedMade = _triedRefused = 0;
    if (!trying) return [self say:@"In use. No shader waits for another try." ok:YES];
    if (!_playing) return [self say:[Shaders(trying) stringByAppendingString:_making ? @" get another try now" : @" get another try when the making goes on"] ok:YES];
    [self say:[Shaders(trying) stringByAppendingString:@" get another try: now where the game asks for them, the others after it"] ok:YES];
    if (gta6rt_d3d12_metal_ask_refused_again)
        dispatch_async(_scripts, ^{ [VIaLog add:@"The running game asks again for %@", Shaders(gta6rt_d3d12_metal_ask_refused_again())]; });
}

- (void)tellTries:(const via::MakerStatus&)now {
    if (!_trying || (now.tried_made == _triedMade && now.tried_refused == _triedRefused)) return;
    _triedMade = now.tried_made, _triedRefused = now.tried_refused;
    _trying = now.trying > 0;
    NSMutableString* s = [NSMutableString stringWithFormat:@"%@ made now", Shaders(now.tried_made)];
    if (now.tried_refused) [s appendFormat:@", %d still cannot be", now.tried_refused];
    if (now.trying) [s appendFormat:@", %d to come", now.trying];
    if (_trying) _said(s, now.tried_refused == 0);
    else [self say:s ok:now.tried_refused == 0];
}

#pragma mark - making them

// Makes the rest, or stops that, as things are now.
- (void)goOn {
    const NSInteger heat = [VIaDeviceInfo thermalLevel];
    _maker->limit(_tight ? 1 : _playing ? kWorkersInGame : heat >= 2 ? 2 : static_cast<int>([VIaDeviceInfo cpuCores]));
    _maker->make_rest(_state == OwnShaders::State::Listed && !_paused && !_playing && heat < 3);
    _making = _maker->status().making;
    [self measureAgain];
    const BOOL works = _making || _preparing;
    [VIaDeviceInfo keepAwake:works for:@"shaders"];
    if (!works && !_playing) {
        [_watch invalidate];
        _watch = nil;
    } else if (!_watch) {
        __weak VIaShaders* weak = self;
        _watch = [NSTimer scheduledTimerWithTimeInterval:1 repeats:YES block:^(NSTimer*) { [weak watch]; }];
    }
}

- (void)watch {
    [self tellRefusals];
    const via::MakerStatus now = _maker->status();
    [self tellTries:now];
    if (_making && !now.making) {
        if (now.error.empty()) [VIaLog add:@"Shaders: all %d are made", now.made];
        else [VIaLog error:@"The making of the shaders stopped: %@", ns_of(now.error)];
        if (_trying && !now.error.empty()) _said([@"The making of the shaders stopped: " stringByAppendingString:ns_of(FirstLine(now.error))], NO);
        _paused = _paused || !now.error.empty();  // it would stop again at once
        [self goOn];
        [self changed];
    }
    if (now.made != _codeCount && -_codeListed.timeIntervalSinceNow > 15) [self listCode];
}

// For the code pages of the developer build.
- (void)listCode {
    if (![VIaDeveloperMode isDeveloperBuild]) return;
    _codeListed = [NSDate date];
    _codeCount = _maker->status().made;
    _codeFolder = [self folderFor:[VIaGame.shared scan]];
    [VIaCodeDesk.shared useShaderFolder:_codeFolder];
}

- (void)tellRefusals {
    for (const std::string& line : _maker->refusals()) [VIaLog warn:@"A shader cannot be translated: %@", ns_of(line)];
}

- (void)setPaused:(BOOL)paused {
    _paused = paused;
    [NSUserDefaults.standardUserDefaults setBool:paused forKey:kPausedKey];
    [self goOn];
    [self changed];
}

- (void)heatChanged { dispatch_async(dispatch_get_main_queue(), ^{ [self goOn]; }); }

- (void)memoryIsTight {
    if (_tight) return;
    _tight = YES;
    [self goOn];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
        self->_tight = NO;
        [self goOn];
    });
}

- (void)measureAgain {
    _since = _making ? [NSDate date] : nil;
    _madeThen = _maker->status().made;
}

- (NSString*)timeLeft {
    const OwnShaders now = [self state];
    const double seconds = -_since.timeIntervalSinceNow;
    const int made = now.made - _madeThen;
    if (!_since || seconds < 30 || made < 20) return nil;
    const double left = seconds / made * (now.all - now.made - now.refused) / 60;
    return left < 1.5 ? @"1 minute" : left < 90 ? [NSString stringWithFormat:@"%.0f minutes", left] : [NSString stringWithFormat:@"%.1f hours", left / 60];
}

#pragma mark - a run

- (NSString*)folderFor:(const Scan&)game {
    if (_state == OwnShaders::State::Listed && !game.brings_shaders()) return [_store stringByAppendingPathComponent:@"apple/spirv"];
    return game.shader_dir.empty() ? nil : ns_of(game.shader_dir);
}

- (NSString*)textureProfile {
    const Scan& game = [VIaGame.shared scan];
    if (game.texture_profile) return [ns_of(game.shader_dir).stringByDeletingLastPathComponent stringByAppendingPathComponent:@"bcpack/history.bcph"];
    return _textures == OwnTextures::State::Ready ? [_store stringByAppendingPathComponent:@"apple/bcpack/history.bcph"] : nil;
}

- (void)startsWithItsShaders:(BOOL)game {
    _playing = YES;
    [self goOn];
    const bool own = game && _state == OwnShaders::State::Listed;
    if (gta6rt_d3d12_metal_set_shader_maker) gta6rt_d3d12_metal_set_shader_maker(own ? MakeForGame : nullptr, own ? _maker.get() : nullptr, kWorkersInGame);
}

- (void)gameEnded {
    _playing = NO;
    [self tellRefusals];
    [self goOn];
    [self look];
    if (_texturesWait && !_preparing && !_stamp.empty()) [self prepareAgain:YES];
}

- (void)deleteAll {
    _stamp.clear();
    [self forget];
    NSString* store = _store;
    dispatch_async(_work, ^{
        for (NSString* part in [NSFileManager.defaultManager contentsOfDirectoryAtPath:store error:nil])
            [NSFileManager.defaultManager removeItemAtPath:[store stringByAppendingPathComponent:part] error:nil];
    });
}

@end
