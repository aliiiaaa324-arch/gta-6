#pragma once

// What this process may do with memory, found out by doing it.
//
// run_memory_probe() maps, protects and unmaps pages and never runs generated code, so it is safe to call whenever the
// details page of the app opens. run_execute_probe() does run two generated instructions (mov 42, ret) through several ways of getting
// executable memory. When the system refuses, it may end the process (a code-signing kill cannot be caught), so the UI
// calls it only when the user asks. A marker file records the way being tried; the next launch reads it and reports
// that way as "ended the app" instead of trying it again.
//
// Plain C++ and POSIX, no Foundation: tests/memory_probe_test.cpp runs it on Linux and macOS as well.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace via::app {

enum class ProbeStatus {
    Ok,       // the system allowed it
    Refused,  // the system said no (detail has the errno)
    Info      // a measured value, neither good nor bad
};

struct ProbeRow {
    std::string key;     // stable id, e.g. "mmap_rwx"
    std::string title;   // what was tried, for people
    ProbeStatus status;
    std::string detail;  // what the system answered
};

// Safe checks. Rows, in order: page_size, code_signing, mmap_rw, mmap_rwx, mmap_jit, mprotect_rx, reserve_max,
// hint_5g (1 GiB at 0x140000000), hint_below_4g (64 MiB at 0x10000000).
std::vector<ProbeRow> run_memory_probe();

// By how much the footprint, the number iOS holds against an app's limit, grows when `bytes` are written: as ordinary memory, and as the
// kind of file the engine keeps the title's memory in (include/gta6rt/file_memory.hpp), made in `dir`. `use` then works with that file's
// memory while it is still mapped.
struct FileMemoryCost {
    std::string error;  // why there was no file; nothing was measured then
    std::int64_t ordinary = 0, file = 0, file_in_use = 0;
};
FileMemoryCost measure_file_memory(const std::string& dir, std::uint64_t bytes, const std::function<void(void*)>& use = {});

struct ExecuteAttempt {
    enum class Outcome {
        Ran,            // the generated code ran and returned 42
        Refused,        // the system refused to map or protect the memory (errno in detail)
        Faulted,        // mapped, but running it raised SIGSEGV/SIGBUS/SIGILL/SIGTRAP (caught)
        WrongResult,    // ran and returned something else
        KilledEarlier,  // an earlier run of this way ended the whole app (marker file); not tried again
        Skipped         // this way does not exist here (no MAP_JIT, no toggle symbol)
    };
    std::string scheme;  // rwx_plain, rw_then_rx, map_jit, map_jit_toggle
    Outcome outcome;
    std::string detail;
};

const char* outcome_name(ExecuteAttempt::Outcome o);

// The results of earlier runs from `state_dir`, with a pending marker turned into a KilledEarlier entry. Empty when the
// test was never run. Creates nothing.
std::vector<ExecuteAttempt> load_execute_results(const std::string& state_dir);

// Tries every way that has not already ended the app, writes the results to `state_dir` and returns them (earlier
// KilledEarlier entries included). `state_dir` must exist and be writable.
std::vector<ExecuteAttempt> run_execute_probe(const std::string& state_dir);

// Forgets the stored results and kills, so every way can be tried again.
void reset_execute_results(const std::string& state_dir);

// Calls `code` as int(*)() with SIGSEGV/SIGBUS/SIGILL/SIGTRAP caught. On a fault, `faulted` is true and `signal` the signal.
struct GuardedCall {
    bool faulted = false;
    int signal = 0;
    int value = 0;
};
GuardedCall call_guarded(const void* code);

// Plain-text report of both lists (what the user copies and sends), headed by `header` lines.
std::string format_report(const std::string& header, const std::vector<ProbeRow>& rows,
                          const std::vector<ExecuteAttempt>& attempts);

}  // namespace via::app
