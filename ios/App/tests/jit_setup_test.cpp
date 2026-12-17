// Host test of JitSetup.cpp: which phones have TXM, what the app tells the user for every state of the engine's code arena, when the
// engine may start, the StikDebug link, and the text of the report.
#include "../JitSetup.h"

#include <cstdio>
#include <string>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

static JitFacts phone(Txm txm, bool debugged, ArenaState arena) {
    JitFacts f;
    f.engine_linked = true;
    f.machine = "iPhone18,2";
    f.os_version = "26.1";
    f.txm = txm;
    f.debugged = debugged;
    f.attached = debugged;  // a debugger that is there is attached; the sticky flag alone is tested separately
    f.arena = arena;
    return f;
}

static void test_txm() {
    // The two target phones, on iOS 26 and 27.
    for (const char* id : {"iPhone18,2", "iPhone19,3", "iPhone19,7"}) {
        CHECK(classify_txm(id, 26) == Txm::Present);
        CHECK(classify_txm(id, 27) == Txm::Present);
    }
    // The first phone with an A15 is the iPhone 13 Pro (iPhone14,2); the iPhone 12 and older have no TXM.
    CHECK(classify_txm("iPhone14,2", 26) == Txm::Present);
    CHECK(classify_txm("iPhone14,7", 26) == Txm::Present);
    CHECK(classify_txm("iPhone15,2", 26) == Txm::Present);
    CHECK(classify_txm("iPhone14,1", 26) == Txm::Absent);
    CHECK(classify_txm("iPhone13,4", 26) == Txm::Absent);
    CHECK(classify_txm("iPhone12,1", 26) == Txm::Absent);
    // Two-digit minor numbers compare as numbers, not as text.
    CHECK(classify_txm("iPhone14,10", 26) == Txm::Present);
    CHECK(classify_txm("iPhone100,1", 26) == Txm::Present);
    // Before iOS 26 no phone uses TXM, whatever the chip.
    CHECK(classify_txm("iPhone18,2", 18) == Txm::Absent);
    CHECK(classify_txm("iPhone15,2", 25) == Txm::Absent);
    // What the rule does not cover is not guessed.
    CHECK(classify_txm("iPhone12,1", 27) == Txm::Unknown);
    CHECK(classify_txm("iPhone18,2", 0) == Txm::Unknown);
    CHECK(classify_txm("", 26) == Txm::Unknown);
    CHECK(classify_txm("iPad14,5", 26) == Txm::Unknown);
    CHECK(classify_txm("iPhone", 26) == Txm::Unknown);
    CHECK(classify_txm("iPhone18", 26) == Txm::Unknown);
    CHECK(classify_txm("iPhone,2", 26) == Txm::Unknown);
    CHECK(classify_txm("x86_64", 26) == Txm::Unknown);
    CHECK(std::string(txm_name(Txm::Present)) == "present" && std::string(txm_name(Txm::Absent)) == "absent");
    CHECK(std::string(txm_name(Txm::Unknown)) == "not known");

    CHECK(os_major_of("26.1.2") == 26 && os_major_of("26") == 26 && os_major_of("18.5") == 18);
    CHECK(os_major_of("") == 0 && os_major_of("x") == 0 && os_major_of(".5") == 0);
}

static void test_no_engine() {
    JitFacts f;  // engine not linked
    const JitAdvice a = advise(f);
    CHECK(a.mode == JitMode::None && a.health == JitHealth::Unavailable && !a.can_prepare && !a.can_open_stikdebug);
    CHECK(has(a.headline, "No engine"));
    CHECK(!engine_may_start(f));
}

static void test_phone_with_txm() {
    {
        // Nothing done yet, no debugger: the first step is StikDebug.
        const JitFacts f = phone(Txm::Present, false, ArenaState::Idle);
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::Split && a.needs_split && a.health == JitHealth::Needs);
        CHECK(a.can_prepare && a.can_open_stikdebug);
        CHECK(has(a.headline, "needs the debugger") && has(a.detail, "StikDebug") && has(a.detail, "universal.js"));
        CHECK(has(a.detail, "has TXM"));
        CHECK(!engine_may_start(f));
    }
    {
        // A debugger is attached but the memory is not prepared: the engine must still not start.
        const JitFacts f = phone(Txm::Present, true, ArenaState::Idle);
        const JitAdvice a = advise(f);
        CHECK(a.health == JitHealth::Needs && a.can_prepare);
        CHECK(has(a.headline, "prepare the code memory") && has(a.detail, "Prepare JIT"));
        CHECK(!engine_may_start(f));  // the plain-mapping rule (CS_DEBUGGED alone) is exactly what kills a TXM phone
    }
    {
        JitFacts f = phone(Txm::Present, false, ArenaState::WaitingForDebugger);
        const JitAdvice a = advise(f);
        CHECK(a.health == JitHealth::Waiting && !a.can_prepare && a.can_open_stikdebug);
        CHECK(has(a.headline, "Waiting for the debugger"));
        CHECK(!engine_may_start(f));
    }
    {
        JitFacts f = phone(Txm::Present, true, ArenaState::Working);
        f.message = "asking the debugger to prepare 256 MiB";
        const JitAdvice a = advise(f);
        CHECK(a.health == JitHealth::Waiting && !a.can_prepare);
        CHECK(has(a.detail, "stop responding") && has(a.detail, "asking the debugger"));
        CHECK(!engine_may_start(f));
    }
    {
        JitFacts f = phone(Txm::Present, true, ArenaState::Ready);
        f.arena_bytes = 256ull << 20;
        f.prepare_millis = 1234;
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::Split && a.health == JitHealth::Ready && !a.can_prepare);
        CHECK(has(a.headline, "JIT is ready") && has(a.detail, "256 MiB") && has(a.detail, "1.2 s"));
        CHECK(engine_may_start(f));
    }
    {
        // Ready without the debugger still attached (it detaches after preparing): the engine may start.
        JitFacts f = phone(Txm::Present, false, ArenaState::Ready);
        f.arena_bytes = 128ull << 20;
        CHECK(engine_may_start(f));
        CHECK(!has(advise(f).detail, " in "));  // no time given: none claimed
    }
    {
        JitFacts f = phone(Txm::Present, true, ArenaState::Failed);
        f.message = "the debugger answered 0xe0000069, not the address of the pages: it is not running the universal.js script";
        f.previous_probe_killed = true;
        const JitAdvice a = advise(f);
        CHECK(a.health == JitHealth::Failed && a.can_prepare);
        CHECK(has(a.detail, "0xe0000069") && has(a.detail, "earlier launch ended in the first run"));
        CHECK(!engine_may_start(f));
    }
    {
        // The earlier launch that ended in the probe is told before the user tries again.
        JitFacts f = phone(Txm::Present, false, ArenaState::Idle);
        f.previous_probe_killed = true;
        CHECK(has(advise(f).detail, "earlier launch ended in the first run"));
    }
}

static void test_flag_without_debugger() {
    // CS_DEBUGGED stays set after the debugger has gone. Nothing may be asked of a debugger that is not there (the break instruction
    // of the protocol ends the process), so the advice goes back to the first step.
    JitFacts f = phone(Txm::Present, true, ArenaState::Idle);
    f.attached = false;
    const JitAdvice a = advise(f);
    CHECK(a.health == JitHealth::Needs && a.can_prepare && has(a.headline, "needs the debugger"));
    CHECK(!engine_may_start(f));
    // A phone without TXM is fine with the sticky flag alone: that is its whole requirement.
    JitFacts g = phone(Txm::Absent, true, ArenaState::Idle);
    g.attached = false;
    CHECK(engine_may_start(g));
    // And a prepared arena stays prepared after the debugger has detached.
    JitFacts h = phone(Txm::Present, true, ArenaState::Ready);
    h.attached = false;
    h.arena_bytes = 256ull << 20;
    CHECK(engine_may_start(h));
}

static void test_unknown_txm_is_treated_as_present() {
    const JitFacts f = phone(Txm::Unknown, true, ArenaState::Idle);
    const JitAdvice a = advise(f);
    CHECK(a.needs_split && a.mode == JitMode::Split);
    CHECK(has(a.detail, "could not tell") && has(a.detail, "treated as present"));
    CHECK(!engine_may_start(f));
}

static void test_phone_without_txm() {
    {
        JitFacts f = phone(Txm::Absent, false, ArenaState::Idle);
        f.machine = "iPhone13,4";
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::Ordinary && !a.needs_split && a.health == JitHealth::Needs);
        CHECK(a.can_open_stikdebug && !a.can_prepare);
        CHECK(has(a.headline, "JIT is off") && has(a.detail, "no TXM"));
        CHECK(!engine_may_start(f));
    }
    {
        const JitFacts f = phone(Txm::Absent, true, ArenaState::Idle);
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::Ordinary && a.health == JitHealth::Ready);
        CHECK(has(a.headline, "JIT is enabled"));
        CHECK(engine_may_start(f));
    }
}

static void test_simulator() {
    {
        JitFacts f = phone(Txm::Unknown, false, ArenaState::Idle);
        f.simulator = true;
        const JitAdvice a = advise(f);
        // The Simulator runs on an ordinary mapping; the stand-in is optional.
        CHECK(a.mode == JitMode::Ordinary && a.health == JitHealth::Ready && a.can_prepare && !a.can_open_stikdebug);
        CHECK(engine_may_start(f));
    }
    {
        JitFacts f = phone(Txm::Unknown, false, ArenaState::Ready);
        f.simulator = true;
        f.arena_bytes = 256ull << 20;
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::StandIn && a.health == JitHealth::Ready);
        CHECK(has(a.headline, "simulator stand-in") && has(a.detail, "256 MiB") && has(a.detail, "no debugger"));
        CHECK(engine_may_start(f));
    }
    {
        JitFacts f = phone(Txm::Unknown, false, ArenaState::Failed);
        f.simulator = true;
        f.message = "mmap failed";
        const JitAdvice a = advise(f);
        CHECK(a.mode == JitMode::StandIn && a.health == JitHealth::Failed && a.can_prepare && a.detail == "mmap failed");
        CHECK(!engine_may_start(f));
    }
    {
        JitFacts f = phone(Txm::Unknown, false, ArenaState::Working);
        f.simulator = true;
        CHECK(advise(f).health == JitHealth::Waiting && !engine_may_start(f));
    }
}

static void test_url() {
    CHECK(stikdebug_enable_jit_url("com.portbeta.app", 1234) == "stikdebug://enable-jit?bundle-id=com.portbeta.app&pid=1234&script-name=universal.js");
    CHECK(stikdebug_enable_jit_url("a b&c=d", 7, "my script.js") == "stikdebug://enable-jit?bundle-id=a%20b%26c%3Dd&pid=7&script-name=my%20script.js");
    CHECK(percent_encode("AZaz09-._~") == "AZaz09-._~");
    CHECK(percent_encode("/?#[]@!$'()*+,;= %") == "%2F%3F%23%5B%5D%40%21%24%27%28%29%2A%2B%2C%3B%3D%20%25");
    CHECK(percent_encode(std::string("\xc3\xa9", 2)) == "%C3%A9");  // bytes, not characters
    CHECK(percent_encode("").empty());
    // The pid of this process is a number in the link, never a signed surprise.
    CHECK(has(stikdebug_enable_jit_url("x", 99999), "&pid=99999&"));
}

static void test_format() {
    CHECK(format_millis(0) == "0 ms" && format_millis(340) == "340 ms" && format_millis(999) == "999 ms");
    CHECK(format_millis(1000) == "1.0 s" && format_millis(1234) == "1.2 s" && format_millis(65432) == "65.4 s");
}

static void test_report() {
    {
        JitFacts f = phone(Txm::Present, true, ArenaState::Ready);
        f.arena_bytes = 256ull << 20;
        f.prepare_millis = 800;
        const std::string r = format_jit_report(f);
        CHECK(has(r, "phone: iPhone18,2, iOS 26.1, TXM: present"));
        CHECK(has(r, "scheme: split (two mappings") && has(r, "prepared by the debugger"));
        CHECK(has(r, "debugger attached right now: yes, code signing flag CS_DEBUGGED: set"));
        CHECK(has(r, "code arena: ready, 256 MiB, prepared in 800 ms"));
        CHECK(has(r, "an earlier launch ended in the first run of the prepared pages: no"));
        CHECK(has(r, "verdict: JIT is ready (the engine may start)"));
        CHECK(!has(r, "message:"));
    }
    {
        JitFacts f = phone(Txm::Present, false, ArenaState::Failed);
        f.message = "no debugger is attached";
        f.previous_probe_killed = true;
        const std::string r = format_jit_report(f);
        CHECK(has(r, "code arena: failed\n") && has(r, "message: no debugger is attached"));
        CHECK(has(r, "debugger attached right now: no, code signing flag CS_DEBUGGED: not set"));
        CHECK(has(r, "first run of the prepared pages: yes"));
        CHECK(has(r, "(the engine is not started)"));
    }
    {
        JitFacts f;
        f.simulator = true;
        const std::string r = format_jit_report(f);
        CHECK(has(r, "phone: unknown, iOS unknown, TXM: not applicable (Simulator)"));
        CHECK(has(r, "scheme: none") && has(r, "verdict: No engine in this build"));
    }
    {
        // A report never claims a state it does not have.
        JitFacts f = phone(Txm::Absent, true, ArenaState::Idle);
        const std::string r = format_jit_report(f);
        CHECK(has(r, "scheme: ordinary (one mapping, written where it runs)") && has(r, "code arena: not prepared"));
    }
}

int main() {
    test_txm();
    test_no_engine();
    test_phone_with_txm();
    test_flag_without_debugger();
    test_unknown_txm_is_treated_as_present();
    test_phone_without_txm();
    test_simulator();
    test_url();
    test_format();
    test_report();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
