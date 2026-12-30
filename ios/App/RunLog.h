#pragma once

// The engine's output, kept on disk, so that a run that ends the app can still be read at the next launch.
//
// On a phone nobody sees the engine's stderr. run_log_begin() points this process's stdout and stderr at a file before the engine
// starts (everything the host prints, FEXCore's crash diagnostics and NSLog included), and drops a marker file. A run that
// returns calls run_log_end(), which removes the marker and records the exit code. A run that ends the app (a crash, iOS closing
// the app for memory, the title's own ExitProcess, which ends the process) leaves the marker behind: the next launch finds it and
// run_log_state() says so, with the last lines of the log, which tell which of these it was (the host prints "title exited with
// code N" just before it ends the process itself).
//
// Files in the directory: engine.log (this run), engine.log.1 (the run before), engine.run (marker: pid), engine.result (pid, exit).
// Plain C++ and POSIX, no Foundation: tests/run_log_test.cpp runs on Linux and macOS as well.

#include <cstddef>
#include <cstdint>
#include <string>

namespace via::app {

struct RunLogState {
    enum class Kind {
        NeverRun,      // no log
        Running,       // the marker is this process's: a run is going on now
        Returned,      // the engine returned to the app; exit_code is what it returned
        EndedByTitle,  // the app ended, and the log's last lines show the title's own exit; exit_code is the title's
        EndedTheApp    // the app ended with no exit line in the log: a crash, or iOS closed the app
    };
    Kind kind = Kind::NeverRun;
    int exit_code = 0;
    uint32_t pid = 0;       // of the run
    std::string started;    // the "started:" line of the header, UTC
    bool frame_test = false;  // the frame test's program ran, not the game
    std::string tail;       // the last lines of the log
    uint64_t log_bytes = 0;
};

std::string run_log_path(const std::string& dir);  // dir/engine.log

// The first line of the header of a run of the frame test (UI/FrameTestScreen.mm).
inline constexpr const char* kFrameTestLine = "run: frame test\n";

// Starts logging: keeps the log of the run before as engine.log.1, makes a new engine.log that begins with `header`, writes the
// marker and sends stdout and stderr to the log (unbuffered). Returns false, with the reason in *error, when that cannot be done
// (the directory cannot be made, or a run is already being logged). A log that passes 64 MiB is cut back to its newest part.
bool run_log_begin(const std::string& dir, const std::string& header, std::string* error);

// Ends a run: writes the exit line, puts stdout and stderr back, records the result and removes the marker. No-op without a begin.
void run_log_end(int exit_code);

// What the files in `dir` say about the last run. `own_pid` is this process's id (a marker with another pid is an ended run).
RunLogState run_log_state(const std::string& dir, uint32_t own_pid, size_t max_lines = 40);

// The last `max_bytes` bytes of engine.log (from a line start), for copying or sharing. Empty when there is no log.
std::string run_log_read_tail(const std::string& dir, size_t max_bytes);

// It ended the app or came back with an error.
bool ended_badly(const RunLogState& s);

// One line for people: what happened in this run.
std::string run_log_summary(const RunLogState& s);

// What the log's last part says about why a run ended the app, in words for people. Both are empty when it says nothing.
struct RunEnd {
    enum class Cause { Unknown, Files, Memory, Gpu, StoodStill, Crash };  // what the next run can do something about (Recovery.h)
    std::string headline, detail;
    Cause cause = Cause::Unknown;
};
RunEnd run_end(const std::string& log_tail);

// Test hook: the size at which the log is cut back (default 64 MiB), checked every 250 ms.
void run_log_set_cap_for_test(uint64_t bytes);

}  // namespace via::app
