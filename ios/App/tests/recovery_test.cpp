// Host test of Recovery.cpp: every step changes something the app has, to a value it takes, and ends somewhere.
#include "../Options.h"
#include "../Recovery.h"

#include <cstdio>
#include <set>

using namespace via::app;
using Cause = RunEnd::Cause;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main() {
    CHECK(changes_of({}).empty() && text_of(Steps{}).empty() && words_of({}).empty());
    for (const Cause none : {Cause::Unknown, Cause::Files}) CHECK(text_of(after({}, none)).empty());

    for (const Cause cause : {Cause::Memory, Cause::Gpu, Cause::StoodStill, Cause::Crash}) {
        Steps s;
        size_t before = 0;
        int steps = 0;
        for (std::string was = "-"; text_of(s) != was && steps < 20; ++steps) {
            was = text_of(s);
            const Changes c = changes_of(s);
            CHECK(steps == 0 || c.size() > before);
            before = c.size();
            std::set<std::string> keys;
            for (const auto& [key, value] : c) CHECK(keys.insert(key).second && checked_value(option(key), value) == value);
            CHECK(text_of(steps_of(text_of(s))) == text_of(s));
            s = after(s, cause);
        }
        CHECK(steps >= 3 && steps <= 5);
    }

    Steps s = after(after({}, Cause::Memory), Cause::Crash);
    CHECK(text_of(s) == "m1c1");
    CHECK(words_of(changes_of({.crash = 1})) == "Processor memory order Full");
    std::set<std::string> keys;
    for (const auto& [key, value] : changes_of(steps_of("m2g2s2c3"))) CHECK(keys.insert(key).second);  // the same thing from two causes: once
    for (const char* odd : {"", "x1", "m", "1m", "mm", "m1c"}) CHECK(text_of(steps_of(odd)) == (std::string(odd) == "m1c" ? "m1" : ""));
    CHECK(steps_of("m9").memory == 2);

    std::printf("recovery_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
