// The engine self-test as a plain program, for the iOS Simulator: CI starts it with `xcrun simctl spawn` (tools/ios/run_sim_tests.py
// picks up every app bundle named *_selftest) and the log shows the report. Exit status: 0 all cases passed, 1 a case failed,
// 2 the engine could not start (the report says why).
//
//   gta6rt_engine_selftest [STATE_DIR] [--jit-standin[=MIB]]
//
// --jit-standin runs the self-test on the split code arena of a phone with TXM (two mappings of the same pages: the translator writes
// through one and the code runs through the other, include/gta6rt/ios_jit.h), with the debugger steps left out because the Simulator
// has no such debugger. FEXCore then writes its code the way it has to on a phone, and a store that goes straight into the pages that
// run is a fault. Without the flag the Simulator's ordinary MAP_JIT mapping is used.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <gta6rt/ios_jit.h>

extern "C" int gta6rt_engine_selftest(const char* state_dir, char* report, size_t capacity);

int main(int argc, char** argv) {
    setenv("GTA6RT_SELFTEST_VERBOSE", "1", 0);  // stage lines on stderr while it runs (the report itself comes at the end)
    const char* state_dir = nullptr;
    bool standin = false;
    uint32_t arena_mib = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--jit-standin", 13) == 0) {
            standin = true;
            if (argv[i][13] == '=') arena_mib = static_cast<uint32_t>(std::strtoul(argv[i] + 14, nullptr, 10));
        } else if (!state_dir) {
            state_dir = argv[i];
        }
    }
    if (standin) {
        gta6rt_ios_jit_set_state_dir(state_dir);
        const int rc = gta6rt_ios_jit_acquire(GTA6RT_JIT_MODE_SPLIT_STANDIN, arena_mib, 0);
        gta6rt_ios_jit_status st;
        gta6rt_ios_jit_status_get(&st);
        std::fprintf(stdout, "split JIT arena (simulator stand-in): %s\n%s\n", rc == GTA6RT_JIT_OK ? "ready" : "NOT READY", st.log);
        if (rc != GTA6RT_JIT_OK) {
            std::fprintf(stdout, "error %d at stage %d: %s\nexit status 2\n", rc, st.stage, st.message);
            std::fflush(stdout);
            return 2;
        }
    }
    std::vector<char> report(1 << 16);
    const int rc = gta6rt_engine_selftest(state_dir, report.data(), report.size());
    std::fputs(report.data(), stdout);
    std::fprintf(stdout, "exit status %d\n", rc);
    std::fflush(stdout);
    return rc;
}
