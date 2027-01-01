// Which renderer an iOS run uses, and the settings of the Metal one. Plain string code, checked by host/tests/ios_metal_route_test.cpp;
// host/src/ios_entry.cpp is the only user.
//
// The Metal route draws the game's world on the Mac, the Vulkan one does not, so the phone takes it whenever its shader texts are there:
// tools/ios/build_shader_corpus.py writes them to apple/metal, beside the apple/spirv folder that LEONIDA_SHADERS names. A value that is
// already set (a debugger launch) wins; GTA6RT_GPU=vulkan keeps the Vulkan route.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "ios_state_paths.h"

namespace gta6rt_ios {

// The manifest of the Metal shader texts that belongs to a translated-shader folder ("" for none given).
inline std::string metal_manifest(const char* shader_dir) {
    std::string dir = shader_dir ? shader_dir : "";
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    const size_t slash = dir.rfind('/');
    return slash == std::string::npos ? std::string() : dir.substr(0, slash) + "/metal/runs/main/manifest.tsv";
}

// `gpu`: GTA6RT_GPU as the caller set it, null when not set.
inline bool use_metal(const char* gpu, bool manifest_exists) {
    return gpu && *gpu ? std::strcmp(gpu, "metal") == 0 : manifest_exists;
}

// `footprint` + `available` (os_proc_available_memory, 0 when iOS says nothing) is where iOS ends the app without a word: the renderer ends
// the run 300 MiB before that, with a line in the log.
inline std::vector<std::pair<std::string, std::string>> metal_env(const std::string& manifest, const char* home, uint64_t footprint,
                                                                  uint64_t available) {
    std::vector<std::pair<std::string, std::string>> env = {
        {"GTA6RT_GPU", "metal"},
        {"GTA6RT_METAL_SHADER_MANIFEST", manifest},
        {"GTA6RT_METAL_DEFAULTS", "off"},  // the Mac's shader overlays: the phone's texts hold their passes already
        {"GTA6RT_METAL_ARCHIVE_DIR", metal_archive_dir(home)},
        // Address space: an iPhone process has 63 GiB in all. The measured run took 4.6 GiB of physical pages and 2.9 GiB of runs.
        {"LEONIDA_XMEM_POOL_GIB", "6"},
        {"GTA6RT_XMEM_POOL_VIRTUAL_GIB", "4"},
        // The title's memory and the renderer's address arena are files, which iOS does not count towards the app's limit
        // (include/gta6rt/file_memory.hpp).
        {"GTA6RT_XMEM_POOL_DIR", title_memory_dir(home)},
        {"GTA6RT_METAL_ARENA_DIR", title_memory_dir(home)},
        // Streamed textures and models at a time; the title's own is 3,977. BareMetalVI-iOS runs with this on an iPhone 17 Pro Max, and
        // found 1,792 to be the least with which a story still loads.
        {"GTA6RT_TITLE_STREAM_MIB", "2048"},
        // The world is enlarged to 1280x720, not 1920x1080, before the last steps of a picture, and the menus are drawn at 1920x1080, not
        // 3840x2160: fewer milliseconds a frame, and some 230 MiB less.
        {"GTA6RT_TITLE_LINES", "720"},
        {"GTA6RT_TITLE_MENU_LINES", "1080"},
        // The Metal copies of the title's large textures leave out the largest sizes, three quarters of each one's memory and more, which a
        // picture as small as the phone's hardly ever samples. They took 1.2 to 1.65 GiB in the world on the Mac.
        {"GTA6RT_METAL_TEXTURE_TRIM", "2"},
        // The title hands a frame over in some 27 batches, each of which waited for a comparison and a copy of its memory (5 ms on the Mac).
        // They go to a thread of their own instead, where the ones that wait share one.
        {"GTA6RT_METAL_SUBMIT_AHEAD", "1"},
        // The thread that goes over the title's memory does so alone: one core can keep the memory busy with that, and the phone's six have the
        // title's threads to run. On a runner with three cores of an M1, three helpers made it no shorter, and a picture of the test title's
        // scene "rhythm" took 156.8 ms of processor time with them and 129.7 without.
        {"LEONIDA_COPY_THREADS", "0"},
        // How long a queue waits for a value that another one is about to write. After 3 s, the renderer's own, it went on without it, and
        // after two such waits it never again waited for that value; a first run that compiles its shaders can take that long.
        {"GTA6RT_METAL_WAIT_WRITER", "10000"},
        // Under 15 frames a second the title's world goes in slow motion: it keeps time down to 6.7 with this. Its sound is worked out 16 times
        // a second in place of up to 66.
        {"GTA6RT_TITLE_STEP_MS", "150"},
        {"GTA6RT_TITLE_SOUND_ROUND_MS", "60"},
        // iOS fails GPU work after some 5 s by itself. Work that is neither done nor failed after this long never will be: a line in the log
        // and the end of the run, not a black screen until the app is closed by hand.
        {"GTA6RT_METAL_CB_ABORT_MS", "45000"},
    };
    // iOS does not keep to one limit: an iPhone 17 Pro Max gave an app 6,655 MiB when it was opened and 8,191 MiB half a minute later, in the
    // background. So the
    // renderer asks again every second and keeps this far from the end; the cap is the limit of the start, for as long as iOS says nothing.
    const uint64_t margin = 300ull << 20, limit = footprint + available;
    if (available && limit > 2 * margin) {
        env.emplace_back("GTA6RT_METAL_FOOTPRINT_CAP_MB", std::to_string((limit - margin) >> 20));
        env.emplace_back("GTA6RT_METAL_FOOTPRINT_MARGIN_MB", std::to_string(margin >> 20));
    }
    return env;
}

}  // namespace gta6rt_ios
