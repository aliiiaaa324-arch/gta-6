#include "LogLines.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <unordered_map>

namespace via::app {

const char* log_level_name(LogLevel l) {
    switch (l) {
        case LogLevel::Error: return "ERROR";
        case LogLevel::Warning: return "WARN";
        case LogLevel::Info: break;
    }
    return "info";
}

const char* log_source_tag(LogSource s) {
    switch (s) {
        case LogSource::App: return "[app] ";
        case LogSource::System: return "[iOS] ";
        case LogSource::Engine: break;
    }
    return "";
}

// ---- the severity of a printed line ------------------------------------------------------------------------------------------

namespace {

struct Token {
    std::string_view text;  // lower case
    std::string_view gap;   // what stands between the token before it and this one
    bool number = false;
    bool zero = false;      // a number that is nothing: 0, 000, 0x0, 0.00
};

constexpr size_t kExamined = 1024;  // the start of a line says what it is
constexpr size_t kMaxTokens = 256;

bool is_word(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; }
bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); }

// The line in lower case, with the typographic apostrophe of Apple's messages ("couldn’t") as a plain one.
size_t lowered(std::string_view line, char* out) {
    size_t n = 0;
    for (size_t i = 0; i < line.size() && n < kExamined; ++i) {
        const unsigned char c = static_cast<unsigned char>(line[i]);
        if (c == 0xE2 && i + 2 < line.size() && line[i + 1] == '\x80' && line[i + 2] == '\x99') {
            out[n++] = '\'';
            i += 2;
        } else {
            out[n++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : static_cast<char>(c);
        }
    }
    return n;
}

size_t tokens_of(std::string_view low, Token* out) {
    size_t count = 0, i = 0, gap_start = 0;
    while (i < low.size() && count < kMaxTokens) {
        if (!is_word(low[i])) {
            ++i;
            continue;
        }
        Token t;
        t.gap = low.substr(gap_start, i - gap_start);
        const size_t start = i;
        if (is_digit(low[i])) {
            t.number = true;
            t.zero = true;
            size_t digits = i;
            if (low[i] == '0' && i + 1 < low.size() && low[i + 1] == 'x') digits = i + 2;
            for (i = digits; i < low.size() && (is_word(low[i]) || (low[i] == '.' && i + 1 < low.size() && is_digit(low[i + 1]))); ++i)
                if (low[i] != '0' && low[i] != '.') t.zero = false;
        } else {
            while (i < low.size() && (is_word(low[i]) || (low[i] == '\'' && i + 1 < low.size() && is_word(low[i + 1])))) ++i;
        }
        t.text = low.substr(start, i - start);
        out[count++] = t;
        gap_start = i;
    }
    return count;
}

const std::unordered_map<std::string_view, LogLevel>& words() {
    static const std::unordered_map<std::string_view, LogLevel> table = [] {
        std::unordered_map<std::string_view, LogLevel> t;
        for (const char* w : {"fatal", "fail", "failed", "failing", "fails", "failure", "failures", "error", "errors", "err", "errno", "crash",
                              "crashed", "crashes", "abort", "aborted", "aborting", "aborts", "assert", "assertion", "asserted", "panic", "corrupt",
                              "corrupted", "corruption", "terminated", "terminating", "uncaught", "threw", "cannot", "can't", "couldn't", "refused",
                              "refusing", "rejected", "rejects", "rejecting", "denied", "invalid", "illegal", "violation", "critical", "culprit",
                              "deadlock", "killed", "faulted", "sigsegv", "sigbus", "sigabrt", "sigill", "sigtrap", "sigfpe", "sigkill", "e_fail",
                              "e_invalidarg", "e_outofmemory", "e_unexpected", "e_accessdenied"})
            t.emplace(w, LogLevel::Error);
        for (const char* w : {"warning", "warnings", "warn", "unsupported", "unimplemented", "unavailable", "unknown", "unidentified", "unexpected",
                              "unexpectedly", "unresolved", "unreadable", "unusable", "undefined", "undecodable", "untranslated", "unbacked", "unmet",
                              "missing", "missed", "absent", "ignored", "ignores", "ignoring", "dropped", "dropping", "drops", "skipped", "skipping",
                              "skip", "refuses", "refusal", "declined", "fallback", "instead", "disabled", "deprecated", "obsolete", "stub", "stubbed",
                              "lacks", "lacking", "requires", "needs", "need", "expected", "beyond", "truncated", "mismatch", "mismatched", "incompatible", "malformed", "misaligned", "stale",
                              "stuck", "stood", "hung", "hang", "hangs", "lost", "bad", "wrong", "broken", "bug", "underrun", "underruns", "overrun",
                              "overruns", "overflow", "overflowed", "leak", "leaked", "leaks", "timeout", "timeouts", "retry", "retrying", "e_notimpl",
                              "e_nointerface", "incomplete", "interrupted", "conflicting", "exceeded", "exceeds", "excluded", "exhausted", "evicted",
                              "backlog", "throttled", "expired", "neither", "nested", "doesn't", "don't", "didn't", "isn't", "wasn't", "won't"})
            t.emplace(w, LogLevel::Warning);
        return t;
    }();
    return table;
}

struct Phrase {
    std::array<std::string_view, 4> words;  // empty: the phrase is shorter; "*" stands for any one word
    LogLevel level;
};

constexpr Phrase kPhrases[] = {
    {{"out", "of", "memory"}, LogLevel::Error},
    {{"segmentation", "fault"}, LogLevel::Error},
    {{"fault", "signal"}, LogLevel::Error},
    {{"could", "not"}, LogLevel::Error},
    {{"can", "not"}, LogLevel::Error},
    {{"unable", "to"}, LogLevel::Error},
    {{"did", "not", "start"}, LogLevel::Error},
    {{"did", "not", "open"}, LogLevel::Error},
    {{"did", "not", "load"}, LogLevel::Error},
    {{"did", "not", "finish"}, LogLevel::Error},
    {{"will", "not", "load"}, LogLevel::Error},
    {{"no", "translated"}, LogLevel::Error},  // a shader of the title that is not in the imported folder
    {{"device", "lost"}, LogLevel::Error},
    {{"device", "removed"}, LogLevel::Error},
    {{"ended", "the", "app"}, LogLevel::Error},
    {{"about", "to", "run", "out"}, LogLevel::Error},
    {{"not", "*"}, LogLevel::Warning},  // not supported, not written, not found, not a number ...
    {{"no", "*"}, LogLevel::Warning},   // no swapchain, no Metal device, no memory type ...
    {{"host", "code", "called"}, LogLevel::Warning},  // answered by the translator, but a mistake of ours
    {{"the", "title", "called"}, LogLevel::Warning},
    {{"never", "reached"}, LogLevel::Warning},
    {{"never", "submitted"}, LogLevel::Warning},
    {{"must", "be"}, LogLevel::Warning},
    {{"falls", "back"}, LogLevel::Warning},
    {{"fell", "back"}, LogLevel::Warning},
    {{"falling", "back"}, LogLevel::Warning},
    {{"timed", "out"}, LogLevel::Warning},
    {{"wait", "over"}, LogLevel::Warning},
    {{"hit", "the", "cap"}, LogLevel::Warning},
    {{"past", "it"}, LogLevel::Warning},
    {{"too", "*"}, LogLevel::Warning},  // too many, too long, too small ...
    {{"over", "budget"}, LogLevel::Warning},
    {{"over", "the", "limit"}, LogLevel::Warning},
    {{"over", "the", "device's"}, LogLevel::Warning},
    {{"write", "limit"}, LogLevel::Warning},
    {{"are", "below"}, LogLevel::Warning},
    {{"is", "full"}, LogLevel::Warning},
    {{"arena", "full"}, LogLevel::Warning},
    {{"queue", "full"}, LogLevel::Warning},
    {{"runs", "past"}, LogLevel::Warning},
    {{"is", "past"}, LogLevel::Warning},
    {{"is", "outside"}, LogLevel::Warning},
    {{"is", "removed"}, LogLevel::Warning},
    {{"out", "of", "range"}, LogLevel::Warning},
    {{"out", "of", "order"}, LogLevel::Warning},
    {{"memory", "pressure"}, LogLevel::Warning},
    {{"memory", "warning"}, LogLevel::Warning},
    {{"stays", "silent"}, LogLevel::Warning},
    {{"cut", "back"}, LogLevel::Warning},
    {{"still", "busy"}, LogLevel::Warning},
    {{"still", "running"}, LogLevel::Warning},
    {{"still", "being"}, LogLevel::Warning},
    {{"gpu", "miss"}, LogLevel::Warning},
    {{"says", "why"}, LogLevel::Warning},
    {{"gave", "up"}, LogLevel::Warning},
    {{"guest", "fault"}, LogLevel::Warning},
    {{"translate", "the", "shaders"}, LogLevel::Warning},  // the imported shader folder is older than this app
    {{"translate", "wave64"}, LogLevel::Warning},
};

// "no" and "not" in front of these say nothing is wrong: "no copy", "no change", "no longer", "not needed", "read-only (not ours)".
constexpr std::string_view kFineAfterNo[] = {"copy", "copies", "change", "changes", "longer", "more", "need", "update", "updates", "add", "packages",
                                             "restart", "actions", "hits", "archive", "virtualquery", "layers", "matter", "logged", "live", "wait"};
constexpr std::string_view kFineAfterNot[] = {"ours", "needed", "yet", "wait", "stamp", "only", "charged", "touched"};

// Lines that describe what will happen on a failure, not a failure.
constexpr std::string_view kPlainText[] = {"print a backtrace", "never times out", "[gov] memory +", "sandbox_extension_issue_file"};

// What iOS says to every app.
constexpr std::string_view kUsualOfSystem[] = {"com.apple.launchservices: ", "com.apple.managedconfiguration: "};

bool has_prefix(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }

// An HRESULT or NTSTATUS that means failure: 0x8xxxxxxx or 0xCxxxxxxx. Without the 0x only the ranges the title's APIs use, because a
// size or an address looks the same.
bool failure_code(std::string_view t) {
    const bool prefixed = has_prefix(t, "0x");
    if (prefixed) t.remove_prefix(2);
    if (t.size() != 8 || !std::all_of(t.begin(), t.end(), is_hex)) return false;
    if (prefixed) return t[0] == '8' || t[0] == 'c';
    for (std::string_view range : {"8000", "8007", "8015", "887a", "8923", "c000"})
        if (has_prefix(t, range)) return true;
    return false;
}

bool only(std::string_view gap, std::string_view allowed) { return gap.find_first_not_of(allowed) == std::string_view::npos; }

template <size_t N>
bool listed(const std::string_view (&words)[N], std::string_view w) {
    return std::find(std::begin(words), std::end(words), w) != std::end(words);
}

// Whether the number at k counts what follows it: "0 title writes dropped", "7 checks, 0 failed", "with 0 underruns", "7 ok 0 failed".
// In "chunk 0 failed" it belongs to the word before it.
bool counts_what_follows(const Token* t, size_t k) {
    static constexpr std::string_view kBefore[] = {"with", "and", "ok", "passed", "built", "made", "done", "loaded", "copied"};
    return k == 0 || !only(t[k].gap, " ") || t[k - 1].number || listed(kBefore, t[k - 1].text);
}

// Whether the words [i, i + length) are a count of nothing, or say that it did not happen: "0 failed", "no errors", "errors: 0",
// "failed allocations: none", "0 call(s) reached unimplemented imports", "without a warning".
bool negated(const Token* t, size_t n, size_t i, size_t length) {
    const size_t after = i + length;
    const auto nothing = [&](size_t k) { return t[k].zero || t[k].text == "none"; };
    if (after < n && t[after].number && !t[after].gap.empty() && only(t[after].gap, " :=") && t[after].gap != " ") return t[after].zero;  // "failed=3"
    if (i > 0) {
        const std::string_view w = t[i - 1].text;
        static constexpr std::string_view kNone[] = {"no", "not", "without", "zero", "never", "any", "if", "none"};
        if (only(t[i].gap, " ") && listed(kNone, w)) return true;
        if (i > 1 && (w == "a" || w == "an" || w == "any") && (t[i - 2].text == "without" || t[i - 2].text == "never")) return true;
    }
    for (size_t k = i; k-- > 0 && i - k <= 8;) {  // the nearest number in the same part of the sentence
        const std::string_view gap = t[k + 1].gap;
        const bool plural = (gap == "(" && t[k + 1].text == "s") || (t[k].text == "s" && gap.size() > 1 && gap[0] == ')' && only(gap.substr(1), " "));
        if (!only(gap, " ") && !plural) break;
        if (!t[k].number) continue;
        if (t[k].zero && counts_what_follows(t, k)) return true;
        break;
    }
    if (after < n && only(t[after].gap, " :=\t") && nothing(after)) return true;
    // "failed allocations: none", "wait errors now = 0"
    return after + 1 < n && !t[after].number && only(t[after].gap, " ") && only(t[after + 1].gap, " :=\t") && !only(t[after + 1].gap, " ") && nothing(after + 1);
}

// A severity the line states itself: "[mvk-error] ...", "[gov] WARNING ...", "error: ...". False when it states none.
bool stated_level(std::string_view line, LogLevel* level) {
    size_t i = 0;
    const auto skip_spaces = [&] {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
    };
    skip_spaces();
    while (i < line.size() && line[i] == '[') {  // the tags in front of the text
        const size_t end = line.find(']', i);
        if (end == std::string_view::npos || end - i > 40) break;
        const std::string_view tag = line.substr(i + 1, end - i - 1);
        const size_t dash = tag.rfind('-');
        const std::string_view last = dash == std::string_view::npos ? tag : tag.substr(dash + 1);
        if (last == "error" || last == "fatal") return *level = LogLevel::Error, true;
        if (last == "warn" || last == "warning") return *level = LogLevel::Warning, true;
        if (last == "info" || last == "debug") return *level = LogLevel::Info, true;
        if (tag.size() > 2 && tag[1] == ' ') {  // gta6rt_log: "[W shims] ..."
            if (tag[0] == 'e') return *level = LogLevel::Error, true;
            if (tag[0] == 'w') return *level = LogLevel::Warning, true;
            if (tag[0] == 'i' || tag[0] == 'd') return *level = LogLevel::Info, true;
        }
        i = end + 1;
        skip_spaces();
    }
    size_t e = i;
    while (e < line.size() && is_word(line[e])) ++e;
    const std::string_view first = line.substr(i, e - i);
    const bool colon = e < line.size() && line[e] == ':';
    if (first == "fatal" || (colon && first == "error")) return *level = LogLevel::Error, true;
    if (colon && (first == "warning" || first == "warn")) return *level = LogLevel::Warning, true;
    if (colon && (first == "info" || first == "note" || first == "debug")) return *level = LogLevel::Info, true;
    return false;
}

}  // namespace

LogLevel classify_line(std::string_view line) {
    char buffer[kExamined];
    const std::string_view low(buffer, lowered(line, buffer));
    LogLevel level = LogLevel::Info;
    if (stated_level(low, &level)) return level;
    for (std::string_view plain : kPlainText)
        if (low.find(plain) != std::string_view::npos) return LogLevel::Info;
    if (has_prefix(low, "[title] ") && low.ends_with(": done")) return LogLevel::Info;  // a change of the title's code, by its name
    Token t[kMaxTokens];
    const size_t n = tokens_of(low, t);
    const auto& table = words();
    for (size_t i = 0; i < n; ++i) {
        LogLevel found = LogLevel::Info;
        size_t length = 1;
        const std::string_view w = t[i].text;
        if (const auto it = table.find(w); it != table.end()) {
            found = it->second;
        } else if (has_prefix(w, "vk_error") || has_prefix(w, "dxgi_error") || has_prefix(w, "unhandled") ||
                   (has_prefix(w, "kern_") && w != "kern_success")) {
            found = LogLevel::Error;
        } else if (has_prefix(w, "exception_")) {
            found = LogLevel::Warning;  // the title may handle it
        } else if (i + 1 < n && (w == "hr" || w == "hresult" || w == "ntstatus") && failure_code(t[i + 1].text)) {
            found = LogLevel::Error;
        } else if (i > 0 && failure_code(w) && t[i].gap.find("->") != std::string_view::npos) {
            found = LogLevel::Error;  // "SubmitUpdate -> 0x80004005"
        } else if (i + 1 < n && w == "returned" && t[i + 1].number && !t[i + 1].zero && low.find("vk") != std::string_view::npos) {
            found = LogLevel::Warning;  // "vkMergePipelineCaches returned -2"
        }
        for (const Phrase& p : kPhrases) {
            if (p.level <= found || p.words[0] != w) continue;
            size_t k = 1;
            while (k < p.words.size() && !p.words[k].empty() && i + k < n && only(t[i + k].gap, " ") && (p.words[k] == "*" || p.words[k] == t[i + k].text)) ++k;
            if (k < p.words.size() && !p.words[k].empty()) continue;
            if (p.words[1] == "*") {  // "no copy", "not needed" and "no errors" are fine
                const std::string_view next = t[i + 1].text;
                if ((w == "no" && listed(kFineAfterNo, next)) || (w == "not" && listed(kFineAfterNot, next)) || table.count(next)) continue;
            }
            found = p.level, length = k;
        }
        if (found <= level || negated(t, n, i, length)) continue;
        level = found;
        if (level == LogLevel::Error) break;
    }
    return level;
}

LogLevel classify_system(std::string_view text) {
    char buffer[kExamined];
    const std::string_view low(buffer, lowered(text, buffer));
    for (std::string_view usual : kUsualOfSystem)
        if (has_prefix(low, usual)) return LogLevel::Info;
    return LogLevel::Warning;
}

std::string_view without_nslog_prefix(std::string_view line) {
    // 2026-12-23 03:01:02.123 Name[88:1234] text   (some systems add the zone after the time: 03:01:02.123456+0000)
    static constexpr std::string_view kShape = "dddd-dd-dd dd:dd:dd";
    if (line.size() < kShape.size() + 4) return line;
    for (size_t i = 0; i < kShape.size(); ++i)
        if (kShape[i] == 'd' ? !is_digit(line[i]) : line[i] != kShape[i]) return line;
    const size_t name = line.find(' ', kShape.size());
    if (name == std::string_view::npos) return line;
    const size_t open = line.find('[', name);
    if (open == std::string_view::npos) return line;
    const size_t close = line.find("] ", open);
    if (close == std::string_view::npos || line.substr(open, close - open).find_first_not_of("0123456789abcdefx:[") != std::string_view::npos) return line;
    return line.substr(close + 2);
}

// ---- lines out of bytes ------------------------------------------------------------------------------------------------------

namespace {

// Drops terminal colour codes and control characters, and replaces what is not UTF-8.
std::string printable(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c == 0x1B && i + 1 < in.size() && in[i + 1] == '[') {  // ESC [ parameters, up to a letter
            i += 2;
            while (i < in.size() && !(in[i] >= '@' && in[i] <= '~')) ++i;
            if (i < in.size()) ++i;
            continue;
        }
        if (c == '\t') {
            out += "    ";
            ++i;
            continue;
        }
        if (c < 0x20 || c == 0x7F) {
            ++i;
            continue;
        }
        if (c < 0x80) {
            out += static_cast<char>(c);
            ++i;
            continue;
        }
        const size_t length = c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
        bool good = length != 0 && i + length <= in.size();
        for (size_t k = 1; good && k < length; ++k) good = (static_cast<unsigned char>(in[i + k]) & 0xC0) == 0x80;
        if (good) {  // no overlong forms, no surrogates, nothing past U+10FFFF
            const unsigned char d = static_cast<unsigned char>(in[i + 1]);
            if ((c == 0xE0 && d < 0xA0) || (c == 0xED && d > 0x9F) || (c == 0xF0 && d < 0x90) || (c == 0xF4 && d > 0x8F)) good = false;
        }
        if (good) {
            out.append(in, i, length);
            i += length;
        } else {
            out += '?';
            ++i;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

}  // namespace

void LineSplitter::emit(const std::function<void(const std::string&)>& line) {
    std::string text = printable(partial_);
    if (dropped_) text += " ... (" + std::to_string(dropped_) + " more bytes)";
    partial_.clear();
    dropped_ = 0;
    if (!text.empty()) line(text);
}

void LineSplitter::feed(std::string_view bytes, const std::function<void(const std::string&)>& line) {
    while (!bytes.empty()) {
        const size_t end = bytes.find('\n');
        const std::string_view part = bytes.substr(0, end);
        const size_t room = partial_.size() < kMaxLine ? kMaxLine - partial_.size() : 0;
        partial_.append(part.substr(0, room));
        dropped_ += part.size() > room ? part.size() - room : 0;
        if (end == std::string_view::npos) return;
        emit(line);
        bytes.remove_prefix(end + 1);
    }
}

void LineSplitter::flush(const std::function<void(const std::string&)>& line) {
    if (!partial_.empty()) emit(line);
}

// ---- the end of a run --------------------------------------------------------------------------------------------------------

void LastErrors::add(std::string_view line) {
    if (line.find("] FATAL: ") != std::string_view::npos) report_ = kReport;  // seh/src/dispatch.cpp, isa/fexcore
    if (report_) --report_;
    else if (classify_line(line) != LogLevel::Error && line.find("[portbeta] ERROR") == std::string_view::npos) return;
    if (lines_.size() == kLines) lines_.pop_front();
    lines_.emplace_back(line);
}

// ---- the store ---------------------------------------------------------------------------------------------------------------

void LogStore::add(LogSource source, LogLevel level, std::string_view text, int64_t time_ms) {
    std::lock_guard<std::mutex> lock(mu_);
    ++version_;
    (level == LogLevel::Error ? counts_.errors : level == LogLevel::Warning ? counts_.warnings : counts_.infos) += 1;
    std::deque<LogEntry>& lines = lines_[static_cast<size_t>(source)][static_cast<size_t>(level)];
    if (!lines.empty() && lines.back().text == text) {
        LogEntry& last = lines.back();
        ++last.repeats;
        last.time_ms = time_ms;
        last.seq = ++seq_;
        return;
    }
    if (lines.size() >= room_) lines.pop_front();
    LogEntry e;
    e.seq = ++seq_;
    e.time_ms = time_ms;
    e.level = level;
    e.source = source;
    e.text.assign(text);
    lines.push_back(std::move(e));
}

void LogStore::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    ++version_;
    for (auto& source : lines_)
        for (auto& lines : source) lines.clear();
    counts_ = Counts();
}

LogStore::Counts LogStore::counts() const {
    std::lock_guard<std::mutex> lock(mu_);
    return counts_;
}

uint64_t LogStore::version() const {
    std::lock_guard<std::mutex> lock(mu_);
    return version_;
}

std::vector<LogEntry> LogStore::newest(LogLevel at_least, size_t limit, const LogSource* only) const {
    std::vector<LogEntry> out;
    std::lock_guard<std::mutex> lock(mu_);
    struct Rest {
        const std::deque<LogEntry>* lines;
        size_t left;
    };
    std::vector<Rest> rest;
    for (size_t source = 0; source < 3; ++source)
        for (size_t level = static_cast<size_t>(at_least); level < 3; ++level)
            if (!only || static_cast<size_t>(*only) == source) rest.push_back({&lines_[source][level], lines_[source][level].size()});
    while (out.size() < limit) {  // newest first, from the ends of the lists
        Rest* best = nullptr;
        for (Rest& r : rest)
            if (r.left && (!best || (*r.lines)[r.left - 1].seq > (*best->lines)[best->left - 1].seq)) best = &r;
        if (!best) break;
        out.push_back((*best->lines)[--best->left]);
    }
    std::reverse(out.begin(), out.end());
    return out;
}

// ---- a growing file ----------------------------------------------------------------------------------------------------------

FileTail::FileTail(std::string path, bool skip_existing) : path_(std::move(path)) {
    if (skip_existing) open_file(true);
}

FileTail::~FileTail() {
    if (fd_ >= 0) ::close(fd_);
}

bool FileTail::open_file(bool at_end) {
    if (fd_ >= 0) ::close(fd_);
    fd_ = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd_ < 0 || ::fstat(fd_, &st) != 0) {
        if (fd_ >= 0) ::close(fd_);
        fd_ = -1;
        return false;
    }
    dev_ = st.st_dev;
    ino_ = st.st_ino;
    at_ = at_end ? st.st_size : 0;
    return true;
}

bool FileTail::read(size_t max_bytes, std::string* out) {
    for (int round = 0; round < 2; ++round) {
        if (fd_ < 0 && !open_file(false)) return false;
        struct stat st;
        if (::fstat(fd_, &st) == 0 && st.st_size < at_) at_ = 0;  // cut back: what is there now was written after the cut
        const size_t had = out->size();
        while (out->size() - had < max_bytes) {
            char b[16384];
            const ssize_t n = ::pread(fd_, b, std::min(sizeof b, max_bytes - (out->size() - had)), at_);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            out->append(b, static_cast<size_t>(n));
            at_ += n;
        }
        if (out->size() > had) return true;
        // Nothing more in this file. Has a new one taken its name?
        if (::stat(path_.c_str(), &st) != 0 || (st.st_dev == dev_ && st.st_ino == ino_)) return false;
        if (!open_file(false)) return false;
    }
    return false;
}

// ---- text --------------------------------------------------------------------------------------------------------------------

std::string clock_text(int64_t time_ms) {
    const time_t t = static_cast<time_t>(time_ms / 1000);
    struct tm tm;
    localtime_r(&t, &tm);
    char b[16];
    std::strftime(b, sizeof b, "%H:%M:%S", &tm);
    return b;
}

std::string format_entries(const std::vector<LogEntry>& entries) {
    std::string out;
    for (const LogEntry& e : entries) {
        out += clock_text(e.time_ms) + " ";
        if (e.level != LogLevel::Info) out += std::string(log_level_name(e.level)) + " ";
        out += log_source_tag(e.source) + e.text;
        if (e.repeats > 1) out += " (x" + std::to_string(e.repeats) + ")";
        out += '\n';
    }
    return out;
}

}  // namespace via::app
