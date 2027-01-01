#pragma once

// The lines of the developer console (UI/Console.h): how a line of output gets its severity, and the store the console shows.
//
// The app's own messages carry a severity (VIaLog). The engine, FEXCore, MoltenVK and Apple's frameworks only print text, so
// classify_line() reads it: what says that something failed is an error, what says that something is missing, ignored or unusual is a
// warning, and a count of zero ("0 failed", "errors: none") is neither. When in doubt a line is a warning rather than nothing.
//
// Plain C++ and POSIX, no Foundation: tests/log_lines_test.cpp runs on Linux and macOS and in the Simulator.

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace via::app {

enum class LogLevel : uint8_t { Info = 0, Warning = 1, Error = 2 };
enum class LogSource : uint8_t { App, Engine, System };  // this app's own code; the engine's output; iOS and its frameworks

const char* log_level_name(LogLevel l);  // "info", "WARN", "ERROR"
const char* log_source_tag(LogSource s);  // "[app] ", "" for the engine, "[iOS] "

// The severity of one line of printed output.
LogLevel classify_line(std::string_view line);

// The severity of a message in iOS's own log, "SUBSYSTEM: TEXT". What iOS calls an error there is one of its frameworks', mostly without
// any effect on the app, so it is a warning at most.
LogLevel classify_system(std::string_view text);

// The message of a line NSLog wrote to stderr: "2026-12-23 03:01:02.123 PortBeta[88:1234] text" gives "text". Any other line is
// returned as it is.
std::string_view without_nslog_prefix(std::string_view line);

// Cuts a stream of bytes into lines, whatever pieces it arrives in. Terminal colour codes and control characters are dropped, bytes
// that are not UTF-8 become "?", and a line longer than kMaxLine is cut (with a note), so that every line can be shown.
class LineSplitter {
public:
    static constexpr size_t kMaxLine = 2000;
    void feed(std::string_view bytes, const std::function<void(const std::string&)>& line);
    void flush(const std::function<void(const std::string&)>& line);  // what is left without a newline

private:
    std::string partial_;
    size_t dropped_ = 0;  // bytes of the current line past the limit
    void emit(const std::function<void(const std::string&)>& line);
};

// What a log says about how its run ended: the last errors, and the engine's report on a fatal exception as it stands. Its stack and
// registers are no errors by themselves, and they are what a crash is found by.
class LastErrors {
public:
    static constexpr size_t kLines = 160, kReport = 80;  // in all; of one report (64 callers, the registers, what happened)
    void add(std::string_view line);
    const std::deque<std::string>& lines() const { return lines_; }  // oldest first

private:
    std::deque<std::string> lines_;
    size_t report_ = 0;  // lines of the report still to come
};

struct LogEntry {
    uint64_t seq = 0;      // order of arrival; a repeated line moves to its newest place
    int64_t time_ms = 0;   // Unix time, of the newest repeat
    LogLevel level = LogLevel::Info;
    LogSource source = LogSource::App;
    uint32_t repeats = 1;  // how often this line came in a row (among the lines of its source and severity)
    std::string text;
};

// Keeps the newest lines. Every source has its own room for each severity, so that a flood of the engine's ordinary output pushes out
// neither an error nor a line of the app.
class LogStore {
public:
    struct Counts {
        uint64_t errors = 0, warnings = 0, infos = 0;  // since the start or the last clear(), repeats included
    };
    explicit LogStore(size_t room = 2000) : room_(room) {}
    void add(LogSource source, LogLevel level, std::string_view text, int64_t time_ms);
    void clear();
    Counts counts() const;
    uint64_t version() const;  // changes with every add and clear
    // The newest `limit` lines of at least that severity, oldest first; of one source when `only` is given.
    std::vector<LogEntry> newest(LogLevel at_least, size_t limit, const LogSource* only = nullptr) const;

private:
    mutable std::mutex mu_;
    const size_t room_;
    std::deque<LogEntry> lines_[3][3];  // by source and severity, each in the order of seq
    Counts counts_;
    uint64_t seq_ = 0, version_ = 0;
};

// Reads what was added to a file another part of this process writes, a piece at a time. The file may appear later, be replaced by a
// new one of the same name, or be cut back to nothing (RunLog.h does all three): reading goes on with the new content.
class FileTail {
public:
    // `skip_existing`: what the file holds now is an earlier run's and is not read.
    FileTail(std::string path, bool skip_existing);
    ~FileTail();
    FileTail(const FileTail&) = delete;
    FileTail& operator=(const FileTail&) = delete;
    // Appends up to `max_bytes` new bytes to *out; false when there was nothing new.
    bool read(size_t max_bytes, std::string* out);

private:
    const std::string path_;
    int fd_ = -1;
    dev_t dev_ = 0;
    ino_t ino_ = 0;
    off_t at_ = 0;
    bool open_file(bool at_end);
};

// "03:01:02" in local time.
std::string clock_text(int64_t time_ms);
// One line per entry, for reading and copying: "03:01:02 ERROR [iOS] text (x3)". The engine's lines carry their own tags ("[rt] ...") and
// get none here; ordinary lines get no severity.
std::string format_entries(const std::vector<LogEntry>& entries);

}  // namespace via::app
