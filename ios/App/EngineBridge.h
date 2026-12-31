#pragma once

// The app's only door into the engine. The engine (host/) is not part of the launcher-only build, so its functions are weak-imported:
// where they are absent, launching reports that plainly instead of pretending to start.

#import <Foundation/Foundation.h>

#include <stdint.h>

#include <string>

// The engine's JIT memory calls and their status record (include/gta6rt/ios_jit.h).
#include <gta6rt/ios_jit.h>
#include <gta6rt/shader_maker.h>

NS_ASSUME_NONNULL_BEGIN

#ifdef __cplusplus
extern "C" {
#endif

// The host's entry (host/src/ios_entry.cpp). Returns 0 when the title ran to a clean exit, a negative gta6rt_status otherwise.
// `metal_layer` is the CAMetalLayer of the full-screen surface.
int gta6rt_host_ios_main(const char* package_dir, const char* exe_path, void* metal_layer) __attribute__((weak_import));

// The engine self-test (host/src/ios_selftest.cpp): runs real x86-64 code through FEXCore in this process and writes a
// report. Returns 0 when every case passed, 1 when a case failed, 2 when the engine could not start (the report says why),
// -1 for bad arguments. `state_dir` receives selftest.marker (the stage being run; it stays if the run ended the app) and
// selftest.report (the last finished report). Weak like the entry point: absent in the launcher-only build.
int gta6rt_engine_selftest(const char* state_dir, char* report, size_t capacity) __attribute__((weak_import));

// The engine's code memory (isa/fexcore/jit_split_ios.cpp, include/gta6rt/ios_jit.h; ios/App/JitBridge.h wraps them). Weak like the entry
// point: absent in the launcher-only build, where nothing is prepared and nothing starts.
void gta6rt_ios_jit_set_state_dir(const char* dir) __attribute__((weak_import));
int gta6rt_ios_jit_debugger_attached(void) __attribute__((weak_import));
int gta6rt_ios_jit_acquire(int mode, uint32_t arena_mib, uint32_t wait_for_debugger_ms) __attribute__((weak_import));
void gta6rt_ios_jit_status_get(gta6rt_ios_jit_status* out) __attribute__((weak_import));

// The on-screen controls as a virtual gamepad of the engine's GameInput layer (shims_gdk/src/gameinput_gc.mm). Weak like
// the entry point: in the launcher-only build they are absent and the calls are skipped. `buttons` are GameInput's
// gamepad bits, sticks -1 ... 1 with up positive, triggers 0 ... 1.
void gta6rt_gameinput_touch_enable(int on) __attribute__((weak_import));
void gta6rt_gameinput_touch_state(uint32_t buttons, float left_trigger, float right_trigger, float lx, float ly, float rx,
                                  float ry) __attribute__((weak_import));

// The GPU programs the engine holds as text (metal/include/gta6rt_metal/own_programs.h). Weak like the entry point.
const char* _Nullable gta6rt_metal_own_program(int index, const char* _Nullable* _Nullable name, const char* _Nullable* _Nullable about, int* _Nullable language, int* _Nullable fast_math)
    __attribute__((weak_import));

// While the engine runs with the Metal renderer (d3d12_metal/shims/d3d12_metal_device.cpp). Weak like the entry point.
// Reads the overlay of changed shaders again: the number of pipelines that are made again at their next use, or -1 with the reason.
int gta6rt_d3d12_metal_reload_shaders(const char* overlay, int* _Nullable shaders, char* error, size_t error_bytes) __attribute__((weak_import));
// Prints a line for everything that was left out of the picture in the last 5 seconds and returns their number; -1: nothing runs.
int gta6rt_d3d12_metal_left_out(void) __attribute__((weak_import));
// Before a game starts: what makes the shaders that its folder lacks, on up to `threads` threads at a time. Null: nothing does.
void gta6rt_d3d12_metal_set_shader_maker(gta6rt_shader_make _Nullable make, void* _Nullable context, unsigned threads) __attribute__((weak_import));
void gta6rt_d3d12_metal_hold(int on) __attribute__((weak_import));  // no picture is made while it is on
void gta6rt_d3d12_metal_between(int how) __attribute__((weak_import));  // frame generation: 0 off, 1 MetalFX, 2 the light way
void gta6rt_d3d12_metal_between_floor(int fps) __attribute__((weak_import));  // none under so many of the game's a second; 0: always
void gta6rt_audio_out_silence(int on) __attribute__((weak_import));  // audio_out/include/gta6rt/audio_out.h
int gta6rt_d3d12_metal_shaders_waiting(void) __attribute__((weak_import));  // how many the game waits for
// What that could not make is asked for again when the game uses it next: the number of those shaders.
int gta6rt_d3d12_metal_ask_refused_again(void) __attribute__((weak_import));

// Settings a running game takes (include/gta6rt/os.h, host/src/title_fixes.h). Weak like the entry point.
void gta6rt_frame_limit_set(int fps) __attribute__((weak_import));  // 0: no limit, 1: steady
void gta6rt_frames_ahead_set(int most) __attribute__((weak_import));  // presented pictures that may wait for the GPU; 0: any
void gta6rt_title_graphics_set(const char* choice) __attribute__((weak_import));  // Options.h, title_graphics()
void gta6rt_title_least_step(int step) __attribute__((weak_import));  // HeatRule.h
// For the performance panel: the size the game draws its world in, and the bytes Metal holds for it, all and in parts.
void gta6rt_title_drawn_size(int* width, int* height) __attribute__((weak_import));
#define GTA6RT_METAL_MEMORY_PARTS 6
uint64_t gta6rt_d3d12_metal_memory_split(uint64_t parts[_Nonnull GTA6RT_METAL_MEMORY_PARTS]) __attribute__((weak_import));  // textures, targets, geometry, tables, copies, other

#ifdef __cplusplus
}
#endif

typedef NS_ENUM(NSInteger, VIaEngineState) {
    VIaEngineStateNotLinked,   // gta6rt_host_ios_main is not part of this build
    VIaEngineStateLinked
};

@interface VIaEngineBridge : NSObject
+ (VIaEngineState)state;
@property(class, nonatomic, readonly) BOOL running;  // from the start of a game to its end; main queue only
+ (void)holdGame:(BOOL)on;  // a running game stands still and is silent
// A live option of Options.h was changed: a running game takes it now, and the next one starts with it anyway.
+ (void)settingsChanged;
// Whether the engine's code memory is in the state its first translated block needs (JitBridge.h has the reasons and the steps).
// On a phone without TXM that is a debugger attached once; on a phone with TXM, which both target phones are, it is the arena the
// debugger prepared. A process that is merely "being debugged" does not count there: starting the engine on it ends the app.
+ (BOOL)jitAvailable;
// Whether this build contains the engine self-test.
+ (BOOL)selfTestAvailable;
// Where the self-test keeps its marker and its last report (Caches/PortBeta, created on demand).
+ (NSString*)selfTestStateDir;
// The last finished report, or nil when the test was never run to the end.
+ (nullable NSString*)selfTestLastReport;
// The stage a run was in when it ended the app, or nil when no run was cut short.
+ (nullable NSString*)selfTestInterruptedStage;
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
                   shaderDir:(nullable NSString*)shaderDir
                  metalLayer:(void*)layer
                  completion:(void (^)(NSString* _Nullable error))completion;
// The frame test's program in the place of a game (UI/FrameTestScreen.h). It runs until the app closes, with the usual settings and no
// limit of the frame rate, whatever the person chose: so two phones can be compared.
+ (BOOL)frameTestAvailable;
+ (void)launchFrameTestOnLayer:(void*)layer completion:(void (^)(NSString* _Nullable error))completion;
@end

NS_ASSUME_NONNULL_END
