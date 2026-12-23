// Host test of the command line the iOS entry gives the host (host/src/ios_launch_args.h): the overlay setting is turned into the host's
// own spelling, the title's 30 s hang watchdog is kept kicked unless the developer asks otherwise, paths with spaces stay one argument,
// and every option is one the host's main.cpp really parses (a renamed option would otherwise be refused only on a phone). The environment
// it sets turns the title's sound on. Plain C++, no engine. Run it with the paths of host/src/main.cpp and audio_out/src/audio_out.cpp.
#include "../src/ios_launch_args.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

using Args = std::vector<std::string>;

static int count_of(const Args& a, const std::string& s) {
    int n = 0;
    for (const auto& x : a) n += x == s;
    return n;
}
// The value that follows option `opt`, or "<none>" when the option is missing or last.
static std::string value_of(const Args& a, const std::string& opt) {
    for (size_t i = 0; i + 1 < a.size(); ++i)
        if (a[i] == opt) return a[i + 1];
    return "<none>";
}

int main(int argc, char** argv) {
    const std::string pkg = "/var/mobile/Containers/Data/Application/AAAA/Documents/Games/GTA VI (Xbox)";
    const std::string exe = pkg + "/game_scarlett_master.exe";
    const std::string run = "/var/mobile/Containers/Data/Application/AAAA/Library/Application Support/PortBeta/run";

    // Nothing set: the base line, the watchdog kept kicked, no overlay option (the host's default stays).
    {
        const Args a = gta6rt_ios::launch_args(pkg.c_str(), exe.c_str(), run, nullptr, nullptr);
        CHECK(a.at(0) == "gta6rt");
        CHECK(count_of(a, "--no-reexec") == 1);
        CHECK(value_of(a, "--seh") == "dispatch");
        CHECK(value_of(a, "--package") == pkg);  // spaces stay inside one argument
        CHECK(value_of(a, "--exe") == exe);
        CHECK(value_of(a, "--run-dir") == run);
        CHECK(value_of(a, "--memory-report") == "30");
        CHECK(value_of(a, "--title-watchdog") == "off");
        CHECK(count_of(a, "--hud") == 0);
        // gta6rt, --no-reexec, five options with a value (--seh --package --exe --run-dir --memory-report: 10), --title-watchdog off (2).
        CHECK(a.size() == 14);
    }
    // The overlay setting: fps is the host's "min", off and full are the host's words, anything else adds nothing.
    {
        CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", "fps", nullptr), "--hud") == "min");
        CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", "off", nullptr), "--hud") == "off");
        CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", "full", nullptr), "--hud") == "full");
        // "min" is the host's own word; the app never stores it, but it is a value the host accepts, so it passes.
        CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", "min", nullptr), "--hud") == "min");
        CHECK(gta6rt_ios::launch_args("p", "e", "r", "fps", nullptr).size() == 16);  // the overlay adds one pair
        for (const char* bad : {"", "FPS", "bogus", "full ", "--hud"}) {
            const Args a = gta6rt_ios::launch_args("p", "e", "r", bad, nullptr);
            CHECK(count_of(a, "--hud") == 0);
            CHECK(a.size() == 14);  // nothing was added for it, not even half of a pair
        }
    }
    // The title's own hang watchdog: only the exact word "on" leaves it armed.
    {
        CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", nullptr, "on"), "--title-watchdog") == "on");
        for (const char* other : {"", "off", "ON", "1", "0", "yes"})
            CHECK(value_of(gta6rt_ios::launch_args("p", "e", "r", nullptr, other), "--title-watchdog") == "off");
        // Exactly one such option, whatever the overlay does.
        CHECK(count_of(gta6rt_ios::launch_args("p", "e", "r", "full", "on"), "--title-watchdog") == 1);
        CHECK(count_of(gta6rt_ios::launch_args("p", "e", "r", "full", nullptr), "--title-watchdog") == 1);
    }
    // The title's own command line comes last, behind "--": one argument a word.
    {
        const Args a = gta6rt_ios::launch_args("p", "e", "r", nullptr, nullptr, "  -one  two=2 ");
        CHECK(a.size() == 17 && a[14] == "--" && a[15] == "-one" && a[16] == "two=2");
        for (const char* none : {"", "   "}) CHECK(gta6rt_ios::launch_args("p", "e", "r", nullptr, nullptr, none).size() == 14);
    }
    // Every option is one the host parses: its main.cpp compares the argument with the option's text (a == "--option").
    if (argc >= 2) {
        std::ifstream in(argv[1], std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(!src.empty());
        const Args a = gta6rt_ios::launch_args("p", "e", "r", "fps", "off");
        int options = 0;
        for (const auto& x : a) {
            if (x.rfind("--", 0) != 0) continue;
            ++options;
            const bool known = src.find("a == \"" + x + "\"") != std::string::npos;
            if (!known) std::printf("option %s is not parsed by %s\n", x.c_str(), argv[1]);
            CHECK(known);
        }
        CHECK(options == 8);  // --no-reexec --seh --package --exe --run-dir --memory-report --hud --title-watchdog
    } else {
        std::printf("FAIL: pass the path of host/src/main.cpp as the first argument\n");
        ++g_failed;
    }
    // The title's sound is asked for by the word audio_out reads as "on"; with the variable unset the phone would be silent.
    if (argc >= 3) {
        std::ifstream in(argv[2], std::ios::binary);
        const std::string src((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const gta6rt_ios::EnvDefault* audio = nullptr;
        for (const gta6rt_ios::EnvDefault& d : gta6rt_ios::kEnvDefaults)
            if (std::string(d.name) == "GTA6RT_AUDIO") audio = &d;
        CHECK(audio && src.find("env(\"GTA6RT_AUDIO\")") != std::string::npos);
        CHECK(audio && src.find("!strcasecmp(v, \"" + std::string(audio->value) + "\")") != std::string::npos);
    } else {
        std::printf("FAIL: pass the path of audio_out/src/audio_out.cpp as the second argument\n");
        ++g_failed;
    }

    std::printf("ios_launch_args_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
