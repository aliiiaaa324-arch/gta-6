// The command line the iOS entry (host/src/ios_entry.cpp, its only user) hands to the host's main(). Plain string code, so that a host test
// can check it (host/tests/ios_launch_args_test.cpp) without an iPhone and without the engine.
//
// What an iOS run passes, and why:
//   --no-reexec             the host must not exec itself again (it is a library inside the app, not a process of its own);
//   --seh dispatch          guest exceptions run the title's own handlers (the host default only logs and aborts);
//   --package/--exe/--run-dir   the game folder, the title's executable, and where the title writes what it keeps;
//   --memory-report 30      a memory line in the kept run log every 30 s, as the Mac launcher asks for: what the run held before iOS ended it;
//   --hud <mode>            the overlay setting of the Graphics tab (PORTBETA_HUD): off, fps (the host's "min") or full;
//   --title-watchdog off    the title's own 30 s hang watchdog (the title ends itself with a "freeze for 30 seconds" crash) is kept
//                           kicked. A first run on a phone does work that a Mac run has behind it (the title's code is translated as it
//                           is first reached, pipelines are built the first time they are asked for); a stall of that length is slow
//                           work, not a hang, and the watchdog would end the run. The kicker only acts on the exact executable it was
//                           written for (host/src/title_watch.cpp checks the bytes at the trap's address first) and leaves the watchdog
//                           armed on any other. PORTBETA_TITLE_WATCHDOG=on keeps the title's watchdog armed, for finding a real hang
//                           (an environment variable: no screen of the app sets it; a debugger launch or a test can);
//   -- <words>              the title's own command line, from PORTBETA_TITLE_ARGS (words between blanks; unset: none).
#pragma once

#include <cstring>
#include <sstream>
#include <string>
#include <vector>

namespace gta6rt_ios {

// Environment the engine reads and an iOS run needs; a value that is already set (a debugger launch) is kept.
struct EnvDefault {
    const char* name;
    const char* value;
};
inline constexpr EnvDefault kEnvDefaults[] = {
    {"GTA6RT_AUDIO", "on"},  // the title's sound goes to the phone's output (audio_out/); unset means off: the title mixes, nothing is heard
};

inline std::vector<std::string> launch_args(const char* package_dir, const char* exe_path, const std::string& run_dir,
                                            const char* hud_env, const char* title_watchdog_env, const char* title_args_env = nullptr) {
    std::vector<std::string> args = {"gta6rt",    "--no-reexec", "--seh",      "dispatch", "--package",
                                     package_dir, "--exe",       exe_path,     "--run-dir", run_dir,
                                     "--memory-report", "30"};
    // The overlay setting: only the three values the host knows; anything else (unset, empty, a typo) leaves the host's default.
    if (hud_env) {
        const std::string mode = std::strcmp(hud_env, "fps") == 0 ? "min" : hud_env;
        if (mode == "off" || mode == "min" || mode == "full") {
            args.push_back("--hud");
            args.push_back(mode);
        }
    }
    const bool armed = title_watchdog_env && std::strcmp(title_watchdog_env, "on") == 0;
    args.push_back("--title-watchdog");
    args.push_back(armed ? "on" : "off");
    std::istringstream words(title_args_env ? title_args_env : "");
    std::string word;
    if (words >> word) {
        args.push_back("--");
        do args.push_back(word);
        while (words >> word);
    }
    return args;
}

}  // namespace gta6rt_ios
