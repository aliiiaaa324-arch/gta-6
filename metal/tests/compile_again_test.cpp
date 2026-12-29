// Host test of gta6rt_metal/compile_again.h.
#include "../include/gta6rt_metal/compile_again.h"

#include <algorithm>
#include <cstdio>
#include <vector>

using namespace gta6rt::metal;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

namespace {
const char* const kAway = "Compilation failed due to an interrupted connection: XPC_ERROR_CONNECTION_INTERRUPTED. This error occurred after multiple retries.";
const char* const kWrong = "program_source:3:5: error: use of undeclared identifier 'x'";

struct Run {
    int tries = 0, slept = 0;
    std::vector<int> pauses;
    double clock = 0;
    bool made = false;
};

// The service answers the first tries with `answers` ("" = compiled), and with the last of them from then on; each takes `seconds`.
Run run(const std::vector<std::string>& answers, double seconds = 0.1) {
    Run r;
    r.made = compile_again(
        [&](std::string& why) {
            why = answers[std::min<std::size_t>(std::size_t(r.tries), answers.size() - 1)];
            ++r.tries;
            r.clock += seconds;
            return why.empty();
        },
        [&](int ms) { r.pauses.push_back(ms); r.clock += ms / 1000.0; }, [&] { return r.clock; });
    return r;
}
}  // namespace

int main() {
    CHECK(compiler_went_away(kAway));
    CHECK(compiler_went_away("Compiler encountered an internal error"));
    CHECK(!compiler_went_away(kWrong) && !compiler_went_away(""));

    Run r = run({""});
    CHECK(r.made && r.tries == 1 && r.pauses.empty());
    r = run({kWrong});  // the program's own fault: once
    CHECK(!r.made && r.tries == 1 && r.pauses.empty());
    r = run({kAway, ""});
    CHECK(r.made && r.tries == 2 && r.pauses == std::vector<int>({250}));
    r = run({kAway, kWrong});
    CHECK(!r.made && r.tries == 2);
    r = run({kAway});  // a thread of the title gives up sooner
    CHECK(!r.made && r.pauses == std::vector<int>({250, 1000}));
    r = run({kAway, ""}, 30);  // Metal tried for half a minute itself
    CHECK(!r.made && r.tries == 1);
    std::thread([] {
        compile_thread = true;
        Run w = run({kAway});
        CHECK(!w.made && w.pauses == std::vector<int>({250, 1000, 4000}));
        w = run({kAway, kAway, kAway, ""});
        CHECK(w.made && w.tries == 4);
    }).join();
    CHECK(!compile_thread);
    std::printf("compile_again_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
