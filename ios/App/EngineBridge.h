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
// Starts the engine on a background queue. `completion` gets nil on success or the reason it could not run.
+ (void)launchWithPackageDir:(NSString*)packageDir
                  executable:(NSString*)exe
                  metalLayer:(void*)layer
                  completion:(void (^)(NSString* error))completion;
@end
