#import "EngineBridge.h"

#import "GameFolder.h"
#import "JitBridge.h"
#import "RunLog.h"
#import "UI/CodeDesk.h"
#import "UI/DeveloperMode.h"
#import "UI/DeviceInfo.h"
#import "UI/LogBuffer.h"
#import "UI/Saves.h"
#import "UI/Settings.h"
#import "UI/Shaders.h"

#include <vector>

static NSString* NS(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

static BOOL gRunning = NO;

using Environment = std::vector<std::pair<std::string, std::string>>;

static NSString* FrameTestFolder() { return [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"FrameTest"]; }
static NSString* FrameTestProgram() { return [FrameTestFolder() stringByAppendingPathComponent:@"test_title.exe"]; }

static Environment FrameTestEnvironment() {
    Environment env = via::app::engine_environment([](const std::string& key) { return key == "fps" ? std::string("max") : via::app::option(key).usual; });
    for (auto& [name, value] : env)
        if (name == "PORTBETA_TITLE_ARGS") value = "scene=load";
#if TARGET_OS_SIMULATOR
    env.emplace_back("GTA6RT_GPU", "vulkan");  // its GPU lacks what the Metal renderer needs
#endif
    return env;
}

@implementation VIaEngineBridge

+ (BOOL)running { return gRunning; }

+ (void)holdGame:(BOOL)on {
    if (gta6rt_d3d12_metal_hold) gta6rt_d3d12_metal_hold(on ? 1 : 0);
    if (gta6rt_audio_out_silence) gta6rt_audio_out_silence(on ? 1 : 0);
}

+ (void)settingsChanged {
    if (!gRunning) return;
    const via::app::ValueOf value_of = [](const std::string& key) { return [VIaSettings.shared usedValueOf:key]; };
    if (gta6rt_d3d12_metal_between) gta6rt_d3d12_metal_between(via::app::between_way(via::app::in_force("between", value_of)));
    if (gta6rt_d3d12_metal_between_floor) gta6rt_d3d12_metal_between_floor(atoi(via::app::in_force("between_floor", value_of).c_str()));
    if (gta6rt_frames_ahead_set) gta6rt_frames_ahead_set(atoi(via::app::in_force("response", value_of).c_str()));
    const std::string fps = via::app::in_force("fps", value_of);
    if (gta6rt_frame_limit_set) gta6rt_frame_limit_set(fps == "max" ? 0 : fps == "steady" ? 1 : atoi(fps.c_str()));
    if (gta6rt_title_graphics_set) gta6rt_title_graphics_set(via::app::title_graphics(value_of).c_str());
}

+ (VIaEngineState)state {
    return gta6rt_host_ios_main != nullptr ? VIaEngineStateLinked : VIaEngineStateNotLinked;
}

+ (BOOL)selfTestAvailable {
    return gta6rt_engine_selftest != nullptr;
}

+ (NSString*)selfTestStateDir {
    NSString* caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES).firstObject;
    NSString* dir = [caches stringByAppendingPathComponent:@"PortBeta"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

+ (NSString*)selfTestLastReport {
    NSString* path = [[self selfTestStateDir] stringByAppendingPathComponent:@"selftest.report"];
    return [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
}

+ (NSString*)selfTestInterruptedStage {
    NSString* path = [[self selfTestStateDir] stringByAppendingPathComponent:@"selftest.marker"];
    NSString* stage = [NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil];
    return stage.length > 0 ? stage : nil;
}

+ (void)runSelfTest:(void (^)(NSString* report, int status))completion {
    if (![self selfTestAvailable]) {
        completion(@"The engine self-test is not part of this build: the engine was not linked into the app (this is the "
                   @"launcher-only build). Nothing was run.",
                   -2);
        return;
    }
    // The engine's translator is started only on code memory it can run: on a phone with TXM a debugger attached is not enough, the pages
    // have to be prepared first, and a start without that ends the app at the first translated block.
    if (![VIaJit engineMayStart]) {
        const via::app::JitAdvice why = [VIaJit advice];
        completion([NSString stringWithFormat:@"The engine self-test was not started: %@. %@", NS(why.headline), NS(why.detail)], 2);
        return;
    }
    NSString* dir = [self selfTestStateDir];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        std::vector<char> buffer(1 << 16);
        const int status = gta6rt_engine_selftest(dir.fileSystemRepresentation, buffer.data(), buffer.size());
        NSString* text = [NSString stringWithUTF8String:buffer.data()] ?: @"(the report was not valid text)";
        dispatch_async(dispatch_get_main_queue(), ^{
            completion(text, status);
        });
    });
}

+ (NSString*)runLogDirectory {
    NSString* dir = [[self selfTestStateDir] stringByAppendingPathComponent:@"engine-log"];
    [NSFileManager.defaultManager createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
    return dir;
}

// What a reader of the saved log needs to know about the run: the phone, what iOS lets the app hold, what it was started with.
+ (NSString*)runLogHeaderForPackage:(NSString*)pkg executable:(NSString*)exe shaderDir:(NSString*)shaderDir environment:(const Environment&)environment {
    const double GiB = double(1ull << 30);
    NSMutableString* h = [NSMutableString new];
    [h appendFormat:@"device: %@, iOS %@\n", [VIaDeviceInfo modelIdentifier], [VIaDeviceInfo systemVersion]];
    [h appendFormat:@"memory: %.2f GiB physical, this app holds %.2f GiB and may allocate %.2f GiB more\n",
                    [VIaDeviceInfo physicalMemory] / GiB, [VIaDeviceInfo residentMemory] / GiB, [VIaDeviceInfo availableMemory] / GiB];
    [h appendString:[VIaJit reportText]];
    [h appendFormat:@"package: %@\nexe: %@\nshaders: %@\ntexture profile: %@\n", pkg, exe, shaderDir.length ? shaderDir : @"none found (no pipeline that needs a shader can be built)",
                    [VIaShaders.shared textureProfile] ?: @"none"];
    [h appendString:NS(via::app::start_files_line(pkg.fileSystemRepresentation, exe.fileSystemRepresentation))];
    for (const auto& [name, value] : environment)
        if (!value.empty()) [h appendFormat:@"env: %@=%@\n", NS(name), NS(value)];
    return h;
}

+ (BOOL)jitAvailable {
    return [VIaJit engineMayStart];
}

+ (void)launchWithPackageDir:(NSString*)packageDir
                  executable:(NSString*)exe
                   shaderDir:(NSString*)shaderDir
                  metalLayer:(void*)layer
                  completion:(void (^)(NSString* error))completion {
    [self launch:packageDir executable:exe shaderDir:shaderDir frameTest:NO metalLayer:layer completion:completion];
}

+ (BOOL)frameTestAvailable {
    return [self state] == VIaEngineStateLinked && [NSFileManager.defaultManager fileExistsAtPath:FrameTestProgram()];
}

+ (void)launchFrameTestOnLayer:(void*)layer completion:(void (^)(NSString* error))completion {
    NSString* folder = FrameTestFolder();
    [self launch:folder executable:FrameTestProgram() shaderDir:[folder stringByAppendingPathComponent:@"shaders/apple/spirv"] frameTest:YES metalLayer:layer completion:completion];
}

+ (void)launch:(NSString*)packageDir executable:(NSString*)exe shaderDir:(NSString*)shaderDir frameTest:(BOOL)test metalLayer:(void*)layer
    completion:(void (^)(NSString* error))completion {
    if ([self state] == VIaEngineStateNotLinked) {
        completion(@"This build of the app has no engine in it (it is the launcher alone), so nothing was started.");
        return;
    }
    if (![self jitAvailable]) {
        const via::app::JitAdvice why = [VIaJit advice];
        completion([NSString stringWithFormat:@"JIT is not ready: %@. %@", NS(why.headline), NS(why.detail)]);
        return;
    }
    if (!test) [VIaSettings.shared learnFromLastRun];  // of a run that came back to the app
    // The engine reads its settings from the environment.
    const Environment environment = test ? FrameTestEnvironment() : [VIaSettings.shared engineEnvironment];
    for (const auto& [name, value] : environment) {
        if (value.empty()) unsetenv(name.c_str());
        else setenv(name.c_str(), value.c_str(), 1);
    }
    setenv("LEONIDA_SAVE_DIR", (test ? NSTemporaryDirectory() : [VIaSaves inUse].folder).fileSystemRepresentation, 1);
    NSString* pkg = [packageDir copy];
    NSString* path = [exe copy];
    // The translated shaders: the engine reads the folder from LEONIDA_SHADERS (it finds none by itself on a phone).
    if (shaderDir.length) setenv("LEONIDA_SHADERS", shaderDir.fileSystemRepresentation, 1);
    else unsetenv("LEONIDA_SHADERS");
    // It looks for the texture profile beside them, but a game folder that brings its shaders can lack one.
    if (NSString* profile = test ? nil : [VIaShaders.shared textureProfile]) setenv("LEONIDA_DSTORAGE_HISTORY", profile.fileSystemRepresentation, 1);
    else unsetenv("LEONIDA_DSTORAGE_HISTORY");
    NSString* header = [self runLogHeaderForPackage:pkg executable:path shaderDir:shaderDir environment:environment];
    if (test) header = [NS(via::app::kFrameTestLine) stringByAppendingString:header];
    // Last, so that what the developer set wins.
    else if ([VIaDeveloperMode isDeveloperBuild]) header = [header stringByAppendingString:[VIaCodeDesk.shared prepareRunWithShaderFolder:shaderDir]];
    // The engine's output goes to a file from here on, so that a run that ends the app can still be read at the next launch.
    std::string logError;
    const BOOL logging = via::app::run_log_begin([self runLogDirectory].fileSystemRepresentation, header.UTF8String, &logError);
    if (!logging) [VIaLog warn:@"The engine's output is not being kept: %@", [NSString stringWithUTF8String:logError.c_str()] ?: @"unknown reason"];
    gRunning = YES;
    [VIaShaders.shared startsWithItsShaders:!test];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        const int rc = gta6rt_host_ios_main(pkg.fileSystemRepresentation, path.fileSystemRepresentation, layer);
        if (logging) via::app::run_log_end(rc);
        dispatch_async(dispatch_get_main_queue(), ^{
            gRunning = NO;
            [VIaShaders.shared gameEnded];
            if ([VIaDeveloperMode isDeveloperBuild] && !test) VIaCodeDesk.shared.running = NO;
            completion(rc == 0 ? nil
                               : [NSString stringWithFormat:@"The engine stopped with status %d.%@", rc,
                                                            logging ? @" What it wrote is kept: Play page, Share log." : @""]);
        });
    });
}

@end
