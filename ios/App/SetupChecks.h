#pragma once

// What stands between the person and the game: the list of the Setup page, each thing with its state, what was found or is to be done, and
// the button that does it, and the one step the Play page offers. UI/Setup.h reads the facts from the phone and carries out the fixes.
//
// Plain C++, no Foundation: tests/setup_checks_test.cpp runs on Linux and macOS and in the Simulator.

#include <cstdint>
#include <string>
#include <vector>

#include "GameFolder.h"
#include "JitSetup.h"
#include "SigningInfo.h"

namespace via::app {

enum class EngineTest { NotRun, Running, Passed, Failed, EndedTheApp };

struct SetupFacts {
    bool have_game = false;
    bool unpack_unfinished = false;  // into this game
    Scan game;
    JitFacts jit;                    // these also say whether the engine is in this build, and whether this is the Simulator
    std::string jit_note;            // why the last press of the JIT button came to nothing
    double jit_seconds = 0;          // for how long the debugger has been preparing the pages
    EngineTest test = EngineTest::NotRun;
    std::string test_note;           // its result line, or the step it ended in
    std::vector<SigningRow> signing;
    uint64_t may_hold_bytes = 0;     // what iOS lets this app hold in memory; 0: not known
    uint64_t free_bytes = 0;         // storage
    bool low_power = false;
    int heat = 0;                    // ProcessInfo.thermalState, 0 to 3
};

struct Check {
    enum class State { Fine, Advice, ToDo, Problem, Working };
    enum class Fix { None, AddGame, FinishUnpacking, EnableJit, TestEngine };
    std::string key;
    std::string title;
    std::string detail;
    State state = State::Fine;
    bool needed = false;  // the game does not start without it
    Fix fix = Fix::None;
    std::string button;   // what the fix is called
};

std::vector<Check> setup_checks(const SetupFacts& f);
const Check* find_check(const std::vector<Check>& checks, const std::string& key);
const Check* next_fix(const std::vector<Check>& checks);  // the first one a button can put right, what the game needs before advice
size_t count_of(const std::vector<Check>& checks, Check::State state);

struct PlayStep {
    std::string headline;
    std::string detail;
    std::string button;
    bool starts_game = false;
    Check::Fix fix = Check::Fix::None;  // what the button does when it does not start the game; None: it can only wait
};
PlayStep play_step(const std::vector<Check>& checks);

}  // namespace via::app
