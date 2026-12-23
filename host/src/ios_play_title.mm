// Runs a game folder through the engine's iPhone entry, the way the app's Play button does, without the app: a Simulator program for CI
// (.github/workflows/ios-build.yml) that plays the test title (tools/ios/test_title) and keeps the frames it presents as pictures.
//
//   gta6rt_play_title --package DIR --exe FILE [--shaders DIR] [--dump DIR[,EVERY]] [--args "WORDS"] [--jit-standin[=MIB]] [--timeout S]
//
// The title renders into a CAMetalLayer that is on no screen. The process ends with the title's exit code; 97: the time was up, 98: the
// code memory could not be prepared, 99: a wrong argument, 96: the engine returned without the title having ended itself.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>

#include <gta6rt/ios_jit.h>

extern "C" int gta6rt_host_ios_main(const char* package_dir, const char* exe_path, void* metal_layer);

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::string package, exe;
    long timeout = 120;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const char* const value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (a.rfind("--jit-standin", 0) == 0) {
            const uint32_t mib = a.size() > 14 ? static_cast<uint32_t>(std::strtoul(a.c_str() + 14, nullptr, 10)) : 0;
            const int rc = gta6rt_ios_jit_acquire(GTA6RT_JIT_MODE_SPLIT_STANDIN, mib, 0);
            if (rc != GTA6RT_JIT_OK) {
                gta6rt_ios_jit_status st;
                gta6rt_ios_jit_status_get(&st);
                std::printf("play_title: no code memory, error %d at stage %d: %s\n", rc, st.stage, st.message);
                return 98;
            }
            continue;
        }
        if (value && a == "--package") package = value;
        else if (value && a == "--exe") exe = value;
        else if (value && a == "--shaders") setenv("LEONIDA_SHADERS", value, 1);
        else if (value && a == "--dump") setenv("LEONIDA_PRESENT_DUMP", value, 1);
        else if (value && a == "--args") setenv("PORTBETA_TITLE_ARGS", value, 1);
        else if (value && a == "--timeout") timeout = std::strtol(value, nullptr, 10);
        else {
            std::printf("play_title: wrong argument %s\n", a.c_str());
            return 99;
        }
        ++i;
    }
    if (package.empty() || exe.empty()) {
        std::printf("play_title: --package and --exe are needed\n");
        return 99;
    }
    @autoreleasepool {
        CAMetalLayer* const layer = [CAMetalLayer layer];
        layer.device = MTLCreateSystemDefaultDevice();
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.drawableSize = CGSizeMake(1280, 720);
        std::printf("play_title: %s on %s\n", exe.c_str(), layer.device.name.UTF8String ?: "no Metal device");
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, int64_t(timeout) * NSEC_PER_SEC), dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
            std::fprintf(stderr, "play_title: the title still ran after %ld s\n", timeout);
            std::fflush(nullptr);
            _exit(97);
        });
        [NSThread detachNewThreadWithBlock:^{
            const int rc = gta6rt_host_ios_main(package.c_str(), exe.c_str(), (__bridge void*)layer);
            std::printf("play_title: the engine returned %d without the title having ended\n", rc);
            std::fflush(nullptr);
            _exit(rc > 0 && rc < 96 ? rc : 96);
        }];
        [NSRunLoop.mainRunLoop addPort:[NSMachPort port] forMode:NSDefaultRunLoopMode];
        for (;;) [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:NSDate.distantFuture];
    }
}
