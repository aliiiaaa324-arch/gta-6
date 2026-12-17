#pragma once

// The developer suite: checks that run inside the app, on the phone, and say what they found.
//
// These are not logic tests. Logic is tested on a host (ios/App/tests/*_test.cpp) and in the Simulator. Each check here asks the
// system of the phone it runs on: it makes a Metal device and runs a kernel on the GPU, unpacks an archive through the system's
// libarchive, writes and reads the app's storage, reads the signature of this install. A check that cannot run on this build or this
// device says "skip" with the reason; it never says "pass" for something it did not do.
//
// The runner is plain C++ (no Foundation, no UIKit) so that its rules are tested on a host (tests/dev_tests_test.cpp):
//   * every check is marked in a file before it runs and unmarked when it returns. A check that ends the app (a crash in a driver, a
//     code-signing kill) leaves its mark; the next run turns the mark into an entry of a list of checks that ended the app, reports
//     those as FAIL and does not run them again unless asked (one that ends the app every time must not lock the user out);
//   * every finished check is appended to a second file, so a run that was cut short still has its first results to show;
//   * an exception thrown by a check is a FAIL with its text, not the end of the suite.
//
// The suite is a developer option (VIaDeveloperMode): nothing here is part of the app a player sees.

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace via::app::dev {

enum class Verdict {
    Pass,  // the check ran and found what it expects
    Fail,  // the check ran and found something wrong, or could not finish
    Skip,  // this build or this device cannot run it (the detail says why): neither good nor bad
    Info   // a measurement with no right or wrong answer (the detail has the figures)
};

const char* verdict_name(Verdict v);  // "pass", "FAIL", "skip", "info"

struct Result {
    Verdict verdict = Verdict::Info;
    std::string detail;  // plain text; the first line is the summary the screen shows, the rest is for the report
};

inline Result pass(std::string detail) { return {Verdict::Pass, std::move(detail)}; }
inline Result fail(std::string detail) { return {Verdict::Fail, std::move(detail)}; }
inline Result skip(std::string why) { return {Verdict::Skip, std::move(why)}; }
inline Result info(std::string detail) { return {Verdict::Info, std::move(detail)}; }

struct Case {
    std::string id;     // "gpu.metal_compute": a group name, a dot, a check name. Stable: the marker and the report use it.
    std::string group;  // "Graphics"
    std::string title;  // what it does, for people
    // Runs the check on the calling thread. Never the main thread: some checks wait for work the main queue has to do.
    std::function<Result()> run;
};

struct Outcome {
    std::string id, group, title;
    Verdict verdict = Verdict::Info;
    std::string detail;
    double millis = 0;
    bool ended_app = false;  // not run: an earlier run of this check ended the app (it is on the list of those)
};

struct Counts {
    int pass = 0, fail = 0, skip = 0, info = 0;
    int total() const { return pass + fail + skip + info; }
};
Counts count(const std::vector<Outcome>& outcomes);

// Empty when the list is usable; otherwise why not (an empty id, a duplicate id, a tab or a newline in a name, no function).
std::string validate_cases(const std::vector<Case>& cases);

// ---- the files the runner keeps in `state_dir` (which must exist and be writable) ------------------------------------------
// The ids of the checks that ended the app in an earlier run, oldest first. A mark left by a run that was cut short is added first.
std::vector<std::string> ended_cases(const std::string& state_dir);
// Forgets one check on that list, or all of them with an empty id.
void forget_ended(const std::string& state_dir, const std::string& id = "");
// The finished checks of the run that is in progress or that was cut short (run_suite appends after each check).
std::vector<Outcome> load_partial(const std::string& state_dir);
// The text stored with store_report by the last run that finished, "" when none.
std::string load_report(const std::string& state_dir);
void store_report(const std::string& state_dir, const std::string& text);

struct RunOptions {
    std::string state_dir;           // "" keeps no marker and no stored results
    bool retry_ended = false;        // run the checks on the list of those that ended the app (otherwise they are reported and skipped)
    std::function<void(size_t index, size_t total, const Case&)> before;  // called before each check
    std::function<void(size_t index, const Outcome&)> after;              // called after each check, also for a reported one
    std::function<bool()> cancelled;                                       // polled between checks: true stops the suite
};

// Runs the checks in order and returns one outcome per check that was reached.
std::vector<Outcome> run_suite(const std::vector<Case>& cases, const RunOptions& options);

// What the user copies and sends: `header` lines, one block per check, the totals, and the list of checks that ended the app.
std::string format_report(const std::string& header, const std::vector<Outcome>& outcomes, const std::vector<std::string>& ended = {});

// "12 pass, 1 FAIL, 3 skip, 2 info"
std::string format_counts(const Counts& c);

// The first line of a detail (the summary the screen shows).
std::string first_line(const std::string& detail);

}  // namespace via::app::dev
