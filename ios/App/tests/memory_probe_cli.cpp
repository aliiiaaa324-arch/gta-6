// Prints what MemoryProbe finds on the machine it runs on (CI uses it on the macOS runner and in the iOS Simulator).
//
//   memory_probe_cli STATE_DIR            the memory checks, and the stored execute results
//   memory_probe_cli STATE_DIR --execute  also runs the code execution test (the system may end this process: run it again
//                                         and the way that did is reported as "ended_the_app")
#include "../MemoryProbe.h"

#include <cstdio>
#include <cstring>
#include <string>

using namespace via::app;

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2) {
        std::fprintf(stderr, "usage: %s STATE_DIR [--execute]\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    const bool execute = argc > 2 && std::strcmp(argv[2], "--execute") == 0;
    const std::vector<ProbeRow> rows = run_memory_probe();
    if (execute) std::printf("running the code execution test (state in %s)...\n", dir.c_str());
    const std::vector<ExecuteAttempt> attempts = execute ? run_execute_probe(dir) : load_execute_results(dir);
    std::printf("%s", format_report("memory_probe_cli", rows, attempts).c_str());
    return 0;
}
