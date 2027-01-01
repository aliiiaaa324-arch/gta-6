// Host test of the renderer an iOS run takes and of the Metal route's settings (host/src/ios_metal_route.h). The arguments are engine
// sources: every setting must be a name one of them reads, so that a renamed one is found here and not on a phone.
#include "../src/ios_metal_route.h"

#include <cstdio>
#include <fstream>
#include <iterator>

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(int argc, char** argv) {
    using namespace gta6rt_ios;
    const std::string want = "/Games/GTA VI (Xbox)/apple/metal/runs/main/manifest.tsv";
    CHECK(metal_manifest("/Games/GTA VI (Xbox)/apple/spirv") == want);
    CHECK(metal_manifest("/Games/GTA VI (Xbox)/apple/spirv//") == want);
    CHECK(metal_manifest(nullptr).empty() && metal_manifest("").empty() && metal_manifest("spirv").empty());

    CHECK(use_metal(nullptr, true) && use_metal("", true));
    CHECK(!use_metal(nullptr, false) && !use_metal("", false));
    CHECK(!use_metal("vulkan", true));
    CHECK(use_metal("metal", false));

    const char* home = "/var/mobile/Containers/Data/Application/AAAA";
    const uint64_t gib = 1ull << 30;
    const auto value = [](const auto& env, const std::string& name) {
        for (const auto& [n, v] : env)
            if (n == name) return v;
        return std::string("<none>");
    };
    const auto env = metal_env(want, home, gib, 11 * gib);
    CHECK(value(env, "GTA6RT_GPU") == "metal");
    CHECK(value(env, "GTA6RT_METAL_SHADER_MANIFEST") == want);
    CHECK(value(env, "GTA6RT_METAL_DEFAULTS") == "off");
    CHECK(value(env, "GTA6RT_METAL_ARCHIVE_DIR") == std::string(home) + "/Library/Caches/PortBeta/metal_archive");
    CHECK(value(env, "GTA6RT_XMEM_POOL_DIR") == std::string(home) + "/Library/Caches/PortBeta/title_memory");
    CHECK(value(env, "GTA6RT_METAL_ARENA_DIR") == value(env, "GTA6RT_XMEM_POOL_DIR"));
    CHECK(value(env, "GTA6RT_METAL_CB_ABORT_MS") == "45000");
    CHECK(value(env, "GTA6RT_METAL_WAIT_WRITER") == "10000");  // two of them end before the title's own 30 s watchdog
    CHECK(value(env, "GTA6RT_TITLE_STEP_MS") == "150" && value(env, "GTA6RT_TITLE_SOUND_ROUND_MS") == "60");
    CHECK(value(env, "GTA6RT_TITLE_LINES") == "720" && value(env, "GTA6RT_TITLE_MENU_LINES") == "1080");
    CHECK(value(env, "GTA6RT_METAL_TEXTURE_TRIM") == "2");
    CHECK(value(env, "GTA6RT_METAL_SUBMIT_AHEAD") == "1");
    CHECK(value(env, "LEONIDA_COPY_THREADS") == "0");
    CHECK(value(env, "GTA6RT_METAL_FOOTPRINT_CAP_MB") == std::to_string(12 * 1024 - 300));
    CHECK(value(env, "GTA6RT_METAL_FOOTPRINT_MARGIN_MB") == "300");
    CHECK(value(metal_env(want, home, gib, 0), "GTA6RT_METAL_FOOTPRINT_MARGIN_MB") == "<none>");
    CHECK(value(metal_env(want, home, gib, 0), "GTA6RT_METAL_FOOTPRINT_CAP_MB") == "<none>");       // iOS said nothing
    CHECK(value(metal_env(want, home, 1 << 20, 1 << 20), "GTA6RT_METAL_FOOTPRINT_CAP_MB") == "<none>");  // no sense in a cap of zero

    std::string sources;
    for (int i = 1; i < argc; ++i) {
        std::ifstream in(argv[i], std::ios::binary);
        sources.append(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(argc >= 4 && !sources.empty());
    for (const auto& [name, v] : env) {
        const bool read = sources.find("\"" + name + "\"") != std::string::npos;
        if (!read) std::printf("nothing reads %s\n", name.c_str());
        CHECK(read);
    }
    std::printf("ios_metal_route_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
