#pragma once

// The app's only door into the engine. The engine (host/) is not linked into the iOS build yet, so the entry point is
// weak-imported: while it is absent, launching reports that plainly instead of pretending to start.

#import <Foundation/Foundation.h>

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Implemented by the host once it is ported to iOS (arm64, FEXCore, Metal). Returns 0 when the title ran to a clean
// exit, a negative gta6rt_status otherwise. `metal_layer` is the CAMetalLayer of the full-screen surface.
int gta6rt_host_ios_main(const char* package_dir, const char* exe_path, void* metal_layer) __attribute__((weak_import));

// The engine self-test (host/src/ios_selftest.cpp): runs real x86-64 code through FEXCore in this process and writes a
// report. Returns 0 when every case passed, 1 when a case failed, 2 when the engine could not start (the report says why),
// -1 for bad arguments. `state_dir` receives selftest.marker (the stage being run; it stays if the run ended the app) and
// selftest.report (the last finished report). Weak like the entry point: absent in the launcher-only build.
int gta6rt_engine_selftest(const char* state_dir, char* report, size_t capacity) __attribute__((weak_import));

// The on-screen controls as a virtual gamepad of the engine's GameInput layer (shims_gdk/src/gameinput_gc.mm). Weak like
// the entry point: in the launcher-only build they are absent and the calls are skipped. `buttons` are GameInput's
// gamepad bits, sticks -1 ... 1 with up positive, triggers 0 ... 1.
void gta6rt_gameinput_touch_enable(int on) __attribute__((weak_import));
void gta6rt_gameinput_touch_state(uint32_t buttons, float left_trigger, float right_trigger, float lx, float ly, float rx,
                                  float ry) __attribute__((weak_import));

#ifdef __cplusplus
}
#endif

typedef NS_ENUM(NSInteger, VIaEngineState) {
    VIaEngineStateNotLinked,   // gta6rt_host_ios_main is not part of this build
    VIaEngineStateLinked
};

@interface VIaEngineBridge : NSObject
+ (VIaEngineState)state;
// Whether executable memory can be made writable then executable (needed by FEXCore's JIT). On iOS this is only true
// while a debugger is attached or the app was started through a JIT-enabling tool.
+ (BOOL)jitAvailable;
// Whether this build contains the engine self-test.
+ (BOOL)selfTestAvailable;
// Where the self-test keeps its marker and its last report (Caches/PortBeta, created on demand).
+ (NSString*)selfTestStateDir;
// The last finished report, or nil when the test was never run to the end.
+ (NSString*)selfTestLastReport;
// The stage a run was in when it ended the app, or nil when no run was cut short.
+ (NSString*)selfTestInterruptedStage;
// Runs the self-test on a background queue (it blocks for a few seconds on its own 8 MiB thread). `completion` is called on the
// main queue with the report text and the exit status documented above.
+ (void)runSelfTest:(void (^)(NSString* report, int status))completion;
// Where the engine's output of each run is kept (Caches/PortBeta/engine-log, see RunLog.h), created on demand.
+ (NSString*)runLogDirectory;
// Starts the engine on a background queue. Its stdout and stderr are kept in the run log (the host prints there; on a phone
// nobody sees stderr). `completion` gets nil on success or the reason it could not run.
// `shaderDir` is the translated shader folder (Scan.shader_dir) or nil: the engine reads it through LEONIDA_SHADERS.
+ (void)launchWithPackageDir:(NSString*)packageDir
                  executable:(NSString*)exe
                   shaderDir:(NSString*)shaderDir
                  metalLayer:(void*)layer
                  completion:(void (^)(NSString* error))completion;
@end
