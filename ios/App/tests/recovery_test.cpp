// Host test of Recovery.cpp: every step changes something the app has, to a value it takes, and ends somewhere.
#include "../Recovery.h"

#include <cstdio>
#include <map>
#include <set>

using namespace via::app;
using Cause = RunEnd::Cause;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// What is in force for a person who chose these and left the rest.
static ValueOf of(std::map<std::string, std::string> chosen) {
    return [chosen](const std::string& key) {
        return in_force(key, [&](const std::string& k) { return chosen.count(k) ? chosen.at(k) : option(k).usual; });
    };
}

static std::string changed(const Steps& s, const ValueOf& own, const std::string& key) {
    for (const auto& [name, value] : changes_of(s, own))
        if (name == key) return value;
    return "";
}

int main() {
    const ValueOf fresh = of({});
    CHECK(changes_of({}, fresh).empty() && text_of(Steps{}).empty() && words_of({}).empty());
    for (const Cause none : {Cause::Unknown, Cause::Files}) CHECK(text_of(after({}, none, fresh)).empty());

    for (const Cause cause : {Cause::Memory, Cause::Gpu, Cause::StoodStill, Cause::Crash}) {
        Steps s;
        size_t before = 0;
        int steps = 0;
        for (std::string was = "-"; text_of(s) != was && steps < 20; ++steps) {
            was = text_of(s);
            const Changes c = changes_of(s, fresh);
            CHECK(steps == 0 || c.size() > before);
            before = c.size();
            std::set<std::string> keys;
            for (const auto& [key, value] : c) CHECK(keys.insert(key).second && checked_value(option(key), value) == value && value != fresh(key));
            CHECK(text_of(steps_of(text_of(s))) == text_of(s));
            s = after(s, cause, fresh);
        }
        CHECK(steps >= 3 && steps <= 5);
    }

    Steps s = after(after({}, Cause::Memory, fresh), Cause::Crash, fresh);
    CHECK(text_of(s) == "m1c1");
    CHECK(words_of(changes_of({.crash = 1}, fresh)) == "Processor memory order Full");
    std::set<std::string> keys;
    for (const auto& [key, value] : changes_of(steps_of("m2g2s2c3"), fresh)) CHECK(keys.insert(key).second);  // the same thing from two causes: once

    // What costs less already stays, what costs more does not.
    const Steps all = steps_of("m2g2s2c3");
    for (const char* less : {"240p", "270p", "360p"}) CHECK(changed(all, of({{"size", less}}), "size").empty());
    for (const char* more : {"480p", "540p", "720p"}) CHECK(changed(all, of({{"size", more}}), "size") == "360p");
    for (const char* less : {"least", "simplest"}) CHECK(changed(all, of({{"far_models", less}}), "far_models").empty());
    for (const char* more : {"simple", "all"}) CHECK(changed(all, of({{"far_models", more}}), "far_models") == "simplest");
    CHECK(changed(all, of({{"people", "all"}}), "people") == "fewest" && changed(all, fresh, "people").empty());

    // With the boost on, the graphics chip's first step changes nothing: the second is taken at once.
    const ValueOf boosted = of({{"boost", "on"}});
    CHECK(changes_of({.gpu = 1}, boosted).empty() && !changes_of({.gpu = 2}, boosted).empty());
    CHECK(text_of(after({}, Cause::Gpu, boosted)) == "g2" && text_of(after({}, Cause::Gpu, fresh)) == "g1");
    CHECK(text_of(after(steps_of("g2"), Cause::Gpu, boosted)) == "g2");

    for (const char* odd : {"", "x1", "m", "1m", "mm", "m1c"}) CHECK(text_of(steps_of(odd)) == (std::string(odd) == "m1c" ? "m1" : ""));
    CHECK(steps_of("m9").memory == 2);

    std::printf("recovery_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
