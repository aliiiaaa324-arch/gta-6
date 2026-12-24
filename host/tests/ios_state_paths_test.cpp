// Host test of the folders the engine uses inside the iOS app container (host/src/ios_state_paths.h): saves must not be in the folder
// iOS may empty, and the Vulkan layer's rebuildable cache folder must not be in the folder that is backed up. Plain C++, no engine.
#include "../src/ios_state_paths.h"

#include <cstdio>
#include <string>

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static bool under(const std::string& path, const std::string& dir) {
    return path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == '/';
}

int main() {
    const char* home = "/var/mobile/Containers/Data/Application/0F3C2B1A-1111-2222-3333-444455556666";
    const std::string state = gta6rt_ios::state_dir(home);
    const std::string cache = gta6rt_ios::pipeline_cache_dir(home);
    const std::string app_support = std::string(home) + "/Library/Application Support";
    const std::string caches = std::string(home) + "/Library/Caches";

    // The exact folders (the host adds overlay, saves, drives under the first one).
    CHECK(state == std::string(home) + "/Library/Application Support/PortBeta/run");
    CHECK(cache == std::string(home) + "/Library/Caches/PortBeta/pipeline_cache");

    // What a player made is in the folder iOS keeps, and nothing of it is under the folder iOS may empty.
    CHECK(under(state, app_support));
    CHECK(!under(state, caches));
    // What can be rebuilt is in the folder iOS may empty, so it is not in the backup and not next to the saves.
    CHECK(under(cache, caches));
    CHECK(!under(cache, app_support));
    CHECK(!under(cache, state));
    CHECK(!under(state, cache));
    CHECK(gta6rt_ios::title_memory_dir(home) == caches + "/PortBeta/title_memory");  // never in a backup, never beside the saves

    // No doubled or trailing slash, so a path built from it by the host (state + "/saves") is clean.
    CHECK(state.find("//") == std::string::npos && cache.find("//") == std::string::npos);
    CHECK(state.back() != '/' && cache.back() != '/');

    // No HOME (or an empty one): the same layout under /tmp, never a path that starts with "Library".
    CHECK(gta6rt_ios::state_dir(nullptr) == "/tmp/Library/Application Support/PortBeta/run");
    CHECK(gta6rt_ios::state_dir("") == "/tmp/Library/Application Support/PortBeta/run");
    CHECK(gta6rt_ios::pipeline_cache_dir(nullptr) == "/tmp/Library/Caches/PortBeta/pipeline_cache");
    CHECK(gta6rt_ios::pipeline_cache_dir("") == "/tmp/Library/Caches/PortBeta/pipeline_cache");

    std::printf("ios_state_paths_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
