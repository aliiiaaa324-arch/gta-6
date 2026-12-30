// iOS entry of the engine. On iOS the host is not a process of its own: it is a static library linked into the Pocket VI
// app (ios/App), main.cpp's main() is compiled as gta6rt_host_main (see host/CMakeLists.txt) and this file is the one
// door the app uses (ios/App/EngineBridge.h declares it weak, so an app built without the engine reports that).
//
// What it does, and nothing more:
//   - runs the host on a thread with the title's 8 MiB stack (GCD queue threads have 512 KiB, the main thread 1 MiB);
//   - passes the arguments and sets the environment an iOS run needs (ios_launch_args.h explains each one: --no-reexec, --seh dispatch,
//     --package, --exe, --run-dir, --memory-report, --hud from PORTBETA_HUD, --title-watchdog off so that a slow first run is not ended by
//     the title's own 30 s hang watchdog, and GTA6RT_AUDIO=on);
//   - picks the renderer: Metal when the game folder has its shader texts, else Vulkan (ios_metal_route.h);
//   - waits for the host to return and hands its exit code back.
// The app's game screen owns a CAMetalLayer. It is handed to d3d12_vulkan/platform/ios_window.mm before the host starts, and the
// first visible window the title creates (through the Win32 window shim, on the title's own thread) renders into that layer, which
// is on the screen the user is looking at. Without a layer the window shim builds a view of its own on the main thread.
#include <mach/mach.h>
#include <os/proc.h>
#include <pthread.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#include "ios_launch_args.h"
#include "ios_metal_route.h"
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

// What the title writes (saves, overlay, registry, drives) goes to Library/Application Support, which iOS keeps, not to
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

uint64_t own_footprint() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return info.phys_footprint;
}

void choose_renderer() {
    const std::string manifest = gta6rt_ios::metal_manifest(std::getenv("LEONIDA_SHADERS"));
    const bool there = !manifest.empty() && ::access(manifest.c_str(), R_OK) == 0;
    if (!gta6rt_ios::use_metal(std::getenv("GTA6RT_GPU"), there)) {
        std::fprintf(stderr, "[rt] ios: renderer: Vulkan%s\n", there ? " (GTA6RT_GPU asks for it)" : ", which does not draw the world: "
                     "the game folder has no Metal shader texts (apple/metal)");
        return;
    }
    if (!there) std::fprintf(stderr, "[rt] ios: error: no Metal shader texts at %s\n", manifest.c_str());
    const char* home = std::getenv("HOME");
    for (const std::string& dir : {gta6rt_ios::metal_archive_dir(home), gta6rt_ios::title_memory_dir(home)}) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) std::fprintf(stderr, "[rt] ios: error: cannot create %s (%s)\n", dir.c_str(), ec.message().c_str());
    }
    std::fprintf(stderr, "[rt] ios: renderer: Metal\n");
    const bool own_cap = std::getenv("GTA6RT_METAL_FOOTPRINT_CAP_MB");
    for (const auto& [name, value] : gta6rt_ios::metal_env(manifest, home, own_footprint(), os_proc_available_memory())) {
        if (own_cap && name == "GTA6RT_METAL_FOOTPRINT_MARGIN_MB") continue;  // the person's cap stays where they put it
        setenv(name.c_str(), value.c_str(), 0);
        std::fprintf(stderr, "[rt] ios:   %s=%s\n", name.c_str(), std::getenv(name.c_str()));
    }
}

}  // namespace

extern "C" int gta6rt_host_ios_main(const char* package_dir, const char* exe_path, void* metal_layer) {
    if (!package_dir || !exe_path) return -1;
    gta6rt_ios_set_render_layer(metal_layer);
    place_pipeline_cache();
    choose_renderer();
    for (const gta6rt_ios::EnvDefault& d : gta6rt_ios::kEnvDefaults) setenv(d.name, d.value, 0);
    Job job;
    // The app's statistics setting: off, fps (the host's "min") or full. The other PORTBETA_* values are not read here:
    // the title picks its own frame interval and resolution. PORTBETA_TITLE_WATCHDOG=on leaves the title's own hang watchdog armed.
    job.args = gta6rt_ios::launch_args(package_dir, exe_path, run_dir(), std::getenv("PORTBETA_HUD"), std::getenv("PORTBETA_TITLE_WATCHDOG"),
                                       std::getenv("PORTBETA_TITLE_ARGS"));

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
