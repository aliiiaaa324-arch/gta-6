// The engine self-test as a plain program, for the iOS Simulator: CI starts it with `xcrun simctl spawn` (tools/ios/run_sim_tests.py
// picks up every app bundle named *_selftest) and the log shows the report. Exit status: 0 all cases passed, 1 a case failed,
// 2 the engine could not start (the report says why).
#include <cstdio>
#include <cstdlib>
#include <vector>

extern "C" int gta6rt_engine_selftest(const char* state_dir, char* report, size_t capacity);

int main(int argc, char** argv) {
    setenv("GTA6RT_SELFTEST_VERBOSE", "1", 0);  // stage lines on stderr while it runs (the report itself comes at the end)
    std::vector<char> report(1 << 16);
    const int rc = gta6rt_engine_selftest(argc > 1 ? argv[1] : nullptr, report.data(), report.size());
    std::fputs(report.data(), stdout);
    std::fprintf(stdout, "exit status %d\n", rc);
    std::fflush(stdout);
    return rc;
}
