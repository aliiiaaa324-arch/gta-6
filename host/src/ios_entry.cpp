// iOS entry of the engine. On iOS the host is not a process of its own: it is a static library linked into the GTA VI Port
// app (ios/App), main.cpp's main() is compiled as gta6rt_host_main (see host/CMakeLists.txt) and this file is the one
// door the app uses (ios/App/EngineBridge.h declares it weak, so an app built without the engine reports that).
//
// What it does, and nothing more:
//   - runs the host on a thread with the title's 8 MiB stack (GCD queue threads have 512 KiB, the main thread 1 MiB);
//   - passes the arguments an iOS run needs: --no-reexec (no exec of the app), --seh dispatch (guest exceptions run the title's
//     handlers; the host default only logs and aborts), --package, --exe, --run-dir, and --hud from PORTBETA_HUD;
//   - waits for the host to return and hands its exit code back.
// The app's game screen owns a CAMetalLayer. It is handed to d3d12_vulkan/platform/ios_window.mm before the host starts, and the
// first visible window the title creates (through the Win32 window shim, on the title's own thread) renders into that layer, which
// is on the screen the user is looking at. Without a layer the window shim builds a view of its own on the main thread.
#include <pthread.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "ios_state_paths.h"

// main.cpp is compiled with -Dmain=gta6rt_host_main (host/CMakeLists.txt). The compiler only exempts the function named
// "main" from name mangling, so the renamed function has C++ linkage: declaring it extern "C" here left the symbol
// undefined at the app's link ("undefined symbol: gta6rt_host_main ... did you mean to declare it as extern "C"?").
int gta6rt_host_main(int argc, char** argv);

// d3d12_vulkan/platform/ios_window.mm: the CAMetalLayer the first visible window renders into (null: the shim makes its own view).
extern "C" void gta6rt_ios_set_render_layer(void* ca_metal_layer);

namespace {

struct Job {
    std::vector<std::string> args;
    int rc = -1;
};

void* run(void* p) {
    auto* job = static_cast<Job*>(p);
    std::vector<char*> argv;
    for (auto& a : job->args) argv.push_back(a.data());
    argv.push_back(nullptr);
    job->rc = gta6rt_host_main(static_cast<int>(job->args.size()), argv.data());
    return nullptr;
}

// What the title writes (saves, overlay, registry, drives) goes to Library/Application Support, which iOS keeps; it used to be under
// Library/Caches, which iOS may empty when the phone runs low on storage. See ios_state_paths.h.
std::string run_dir() { return gta6rt_ios::state_dir(std::getenv("HOME")); }  // HOME: the app container

// The Vulkan layer's cache folder (the boot manifest, and the pipeline cache file where the driver uses it) can be rebuilt, so it stays
// in Library/Caches: outside the backup, and not next to the saves. The host would put it under the run directory unless
// LEONIDA_PIPELINE_CACHE_DIR is set (host/src/main.cpp, configure_vulkan); a value set by the caller wins.
void place_pipeline_cache() {
    if (const char* already = std::getenv("LEONIDA_PIPELINE_CACHE_DIR"); already && *already) return;
    const std::string dir = gta6rt_ios::pipeline_cache_dir(std::getenv("HOME"));
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        std::fprintf(stderr, "[rt] ios: cannot create %s (%s); the pipeline cache goes under the run directory\n", dir.c_str(),
                     ec.message().c_str());
        return;
    }
    setenv("LEONIDA_PIPELINE_CACHE_DIR", dir.c_str(), 1);
}

}  // namespace

extern "C" int gta6rt_host_ios_main(const char* package_dir, const char* exe_path, void* metal_layer) {
    if (!package_dir || !exe_path) return -1;
    gta6rt_ios_set_render_layer(metal_layer);
    place_pipeline_cache();
    Job job;
    job.args = {"gta6rt", "--no-reexec", "--seh", "dispatch", "--package", package_dir, "--exe", exe_path, "--run-dir", run_dir()};
    // The app's overlay setting (Graphics tab): off, fps (the host's "min") or full. The other PORTBETA_* values are not read here:
    // the title picks its own frame interval and resolution.
    if (const char* hud = std::getenv("PORTBETA_HUD")) {
        const std::string mode = std::string(hud) == "fps" ? "min" : hud;
        if (mode == "off" || mode == "min" || mode == "full") {
            job.args.push_back("--hud");
            job.args.push_back(mode);
        }
    }

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8u << 20);
    pthread_t thread;
    const int err = pthread_create(&thread, &attr, run, &job);
    pthread_attr_destroy(&attr);
    if (err != 0) {
        std::fprintf(stderr, "[rt] ios: cannot start the engine thread (%d)\n", err);
        return -1;
    }
    pthread_join(thread, nullptr);
    return job.rc;
}
