#pragma once

// What the app has to do before the engine may start, as plain decisions: is this a phone with TXM, what does the engine say about
// its code memory, which step is next, and the link that asks StikDebug to attach.
//
// Why it is a decision at all (the engine side is isa/fexcore/jit_arena.h, include/gta6rt/ios_jit.h; ios/STATUS.md has the long
// version): a phone without TXM runs translated code from one mapping that is written where it runs, and for that a debugger
// attached once is enough (the code-signing flag CS_DEBUGGED). A phone with TXM, which both target phones (iPhone 17 Pro Max and
// iPhone 18 Pro Max) are, grants no such mapping. The code has to run through one mapping and be written through a second one, and
// the pages that run it have to be prepared through the debug connection by StikDebug's universal.js script before the engine
// starts. Starting the engine without that ends the app at the first translated block, so nothing starts until this module says
// the code memory is ready.
//
// Plain C++, no Foundation: tests/jit_setup_test.cpp runs on Linux and macOS as well.

#include <cstdint>
#include <string>
#include <vector>

namespace via::app {

// Whether the phone has TXM (the Trusted Execution Monitor). The rule is the one StikDebug itself applies to decide whether a phone
// needs its TXM script: TXM is in use from iOS 26 on, on an iPhone with an A15 or newer chip, which are the identifiers from
// iPhone14,2 up (the iPhone 13 Pro is the first). The iPhone 17 Pro Max and the iPhone 18 Pro Max are well inside it.
enum class Txm { Present, Absent, Unknown };

// `machine` is uname's machine string ("iPhone18,2"), `os_major` the major version of iOS (26). Unknown when either is unreadable or
// the phone is outside what the rule covers (it is only ever Present for an identifier the rule lists).
Txm classify_txm(const std::string& machine, int os_major);
const char* txm_name(Txm t);  // "present", "absent", "not known"

// "26.1.2" -> 26; 0 when the text does not start with a number.
int os_major_of(const std::string& version);

// The state of the engine's code arena, as the engine reports it (the same values as gta6rt_ios_jit_state, without that header).
enum class ArenaState { Idle, WaitingForDebugger, Working, Ready, Failed };

struct JitFacts {
    bool engine_linked = false;  // this build contains the engine's JIT calls
    bool simulator = false;
    std::string machine;         // "iPhone18,2": for the report only
    std::string os_version;      // "26.1": for the report only
    Txm txm = Txm::Unknown;
    bool debugged = false;       // the process has CS_DEBUGGED (sticky: it stays set after the debugger has gone)
    bool attached = false;       // a debugger is attached right now (the engine's word for it; a break instruction is only safe then)
    ArenaState arena = ArenaState::Idle;
    std::string message;         // what the engine said last (the reason of a failure, or the step it is on)
    uint64_t arena_bytes = 0;
    uint64_t prepare_millis = 0;
    bool previous_probe_killed = false;  // an earlier launch ended inside the first run of the prepared pages
};

// How the engine's code memory is, or will be, arranged.
enum class JitMode {
    None,     // nothing to arrange (no engine in this build)
    Ordinary, // one mapping, written where it runs: a phone without TXM, with a debugger attached
    Split,    // two mappings of the same pages, the pages that run code prepared by the debugger: a phone with TXM
    StandIn   // the same two mappings without a debugger: the Simulator's test stand-in
};

enum class JitHealth { Unavailable, Needs, Waiting, Failed, Ready };

struct JitAdvice {
    JitMode mode = JitMode::None;
    JitHealth health = JitHealth::Unavailable;
    bool can_prepare = false;         // the Prepare button does something now
    bool can_open_stikdebug = false;  // the button that opens StikDebug makes sense
    bool needs_split = false;         // a debugger-prepared arena is required before the engine starts
    std::string headline;
    std::string detail;
};

// The one decision the Device tab shows. Pure: the same facts give the same answer.
JitAdvice advise(const JitFacts& f);

// The engine may start only when this is true: the code memory is in the state the engine's first translated block needs.
inline bool engine_may_start(const JitFacts& f) { return advise(f).health == JitHealth::Ready; }

// stikdebug://enable-jit?bundle-id=...&pid=...&script-name=universal.js. StikDebug reads the pid and the bundle id of the app to attach
// to and the name of one of its own scripts; universal.js is the script that understands the protocol of the engine's prepare calls.
std::string stikdebug_enable_jit_url(const std::string& bundle_id, int pid, const std::string& script_name = "universal.js");

// Percent-encodes everything but the unreserved characters of RFC 3986.
std::string percent_encode(const std::string& s);

// "1.2 s", "340 ms", for the time the debugger took.
std::string format_millis(uint64_t ms);

// The paragraph of the copied report.
std::string format_jit_report(const JitFacts& f);

}  // namespace via::app
