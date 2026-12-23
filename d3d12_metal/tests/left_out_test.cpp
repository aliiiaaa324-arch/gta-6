// The lines of metal_left_out.h. Plain C++: runs on Linux, macOS and in CI's host tests.

#include "metal_left_out.h"

#include <cstdio>

using leonida::LeftOut;
using Kind = LeftOut::Kind;

static int g_checks = 0, g_failed = 0;
#define SAYS(expression, expected)                                                                                              \
    do {                                                                                                                        \
        ++g_checks;                                                                                                             \
        if (const std::string got = (expression); got != (expected)) {                                                          \
            ++g_failed;                                                                                                         \
            std::printf("line %d:\n  expected \"%s\"\n  got      \"%s\"\n", __LINE__, std::string(expected).c_str(), got.c_str()); \
        }                                                                                                                       \
    } while (0)
#define CHECK(c)                                                            \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(c)) ++g_failed, std::printf("line %d: %s\n", __LINE__, #c);   \
    } while (0)

int main() {
    LeftOut l;
    // A pipeline that is being compiled: one line, then silence, then the line that it is there.
    SAYS(l.back("vs_hair,ps_hair", 1), "");
    SAYS(l.add(Kind::draw, "vs_hair,ps_hair", "draw indexed", "pipeline compiling", true, 10),
         "warning: not drawn yet: vs_hair,ps_hair (draw indexed): pipeline compiling");
    for (int i = 0; i < 41; ++i) SAYS(l.add(Kind::draw, "vs_hair,ps_hair", "draw indexed", "pipeline compiling", true, 10.5), "");
    SAYS(l.back("vs_hair", 11), "");  // a name that only begins the same
    SAYS(l.back("vs_hair,ps_hair", 11.5), "note: drawn again: vs_hair,ps_hair, after 1.5 s, left out 42 times");
    SAYS(l.back("vs_hair,ps_hair", 12), "");

    // The second time it goes there is no new line until the 100th, and none about its return without one.
    SAYS(l.add(Kind::draw, "vs_hair,ps_hair", "draw indexed", "pipeline compiling", true, 20), "");
    CHECK(l.now(20.5, 1).size() == 1 && l.now(22, 1).empty());
    SAYS(l.back("vs_hair,ps_hair", 21), "");
    CHECK(l.now(21, 5).empty());

    // Another reason is another line, and what does not end by itself is an error.
    SAYS(l.add(Kind::draw, "vs_hair,ps_hair", "draw indexed", "vertex buffer unknown", false, 30),
         "error: not drawn: vs_hair,ps_hair (draw indexed): vertex buffer unknown");
    int lines = 0;
    std::string last;
    for (int i = 2; i <= 10000; ++i)
        if (const std::string s = l.add(Kind::draw, "vs_hair,ps_hair", "draw indexed", "vertex buffer unknown", false, 31); !s.empty()) ++lines, last = s;
    CHECK(lines == 2);
    SAYS(last, "error: not drawn: vs_hair,ps_hair (draw indexed): vertex buffer unknown (10000 times)");

    SAYS(l.add(Kind::compute, "cs_light", "dispatch", "PSO refused: no Metal library: x", false, 32), "error: not run: cs_light (dispatch): PSO refused: no Metal library: x");
    SAYS(l.add(Kind::texture, "texture 0x7012340000", "512x512, format 71", "over the budget", false, 33),
         "error: not shown: texture 0x7012340000 (512x512, format 71): over the budget");
    const auto now = l.now(33, 5);
    CHECK(now.size() == 3);
    if (now.size() == 3) {
        SAYS(now[0], "error: still not run: cs_light (dispatch): PSO refused: no Metal library: x (once)");
        SAYS(now[1], "error: still not shown: texture 0x7012340000 (512x512, format 71): over the budget (once)");
        SAYS(now[2], "error: still not drawn: vs_hair,ps_hair (draw indexed): vertex buffer unknown (10000 times)");
    }
    SAYS(l.back("texture 0x7012340000", 35), "note: shown again: texture 0x7012340000, after 2.0 s, left out once");

    // A run that leaves out without end stays bounded, and says so once.
    LeftOut many;
    lines = 0;
    for (int i = 0; i < 30000; ++i) {
        const std::string s = many.add(Kind::texture, "texture " + std::to_string(i), "1x1", "over the budget", false, 1);
        if (s.empty()) continue;
        ++lines, last = s;
    }
    CHECK(lines == 20001);
    SAYS(last, "error: more than 20000 different things were left out: new ones get no line");

    std::printf("left_out_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
