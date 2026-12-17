#include "DevTests.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <set>
#include <sstream>

namespace via::app::dev {

const char* verdict_name(Verdict v) {
    switch (v) {
        case Verdict::Pass: return "pass";
        case Verdict::Fail: return "FAIL";
        case Verdict::Skip: return "skip";
        case Verdict::Info: return "info";
    }
    return "?";
}

Counts count(const std::vector<Outcome>& outcomes) {
    Counts c;
    for (const Outcome& o : outcomes) {
        switch (o.verdict) {
            case Verdict::Pass: ++c.pass; break;
            case Verdict::Fail: ++c.fail; break;
            case Verdict::Skip: ++c.skip; break;
            case Verdict::Info: ++c.info; break;
        }
    }
    return c;
}

std::string format_counts(const Counts& c) {
    return std::to_string(c.pass) + " pass, " + std::to_string(c.fail) + " FAIL, " + std::to_string(c.skip) + " skip, " +
           std::to_string(c.info) + " info";
}

std::string first_line(const std::string& detail) {
    const size_t nl = detail.find('\n');
    return nl == std::string::npos ? detail : detail.substr(0, nl);
}

namespace {

bool has_control(const std::string& s) { return s.find_first_of("\t\n\r") != std::string::npos; }

constexpr const char* kRunning = "devtests.running";  // the id of the check that is running now
constexpr const char* kEnded = "devtests.ended";      // one id per line: the checks that ended the app
constexpr const char* kPartial = "devtests.partial";  // the finished checks of the current run
constexpr const char* kReport = "devtests.report";    // the report of the last run that finished

std::string path_of(const std::string& dir, const char* name) { return dir + "/" + name; }

bool write_file(const std::string& path, const std::string& text, bool append) {
    FILE* f = std::fopen(path.c_str(), append ? "ab" : "wb");
    if (!f) return false;
    const bool ok = text.empty() || std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;  // fclose hands the bytes to the system: they survive the app being ended
}

std::string read_file(const std::string& path) {
    std::string out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    char buffer[4096];
    size_t n;
    while ((n = std::fread(buffer, 1, sizeof buffer, f)) > 0) out.append(buffer, n);
    std::fclose(f);
    return out;
}

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

// The detail of a finished check in one line of the partial file: backslash, tab, newline and return are escaped.
std::string escape(const std::string& s) {
    std::string out;
    for (char ch : s) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '\t': out += "\\t"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            default: out += ch;
        }
    }
    return out;
}

std::string unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        switch (s[++i]) {
            case '\\': out += '\\'; break;
            case 't': out += '\t'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            default: out += '\\'; out += s[i];
        }
    }
    return out;
}

std::vector<std::string> split_tabs(const std::string& line) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t tab = line.find('\t', from);
        if (tab == std::string::npos) {
            out.push_back(line.substr(from));
            return out;
        }
        out.push_back(line.substr(from, tab - from));
        from = tab + 1;
    }
}

bool parse_verdict(const std::string& s, Verdict* v) {
    for (Verdict candidate : {Verdict::Pass, Verdict::Fail, Verdict::Skip, Verdict::Info}) {
        if (s == verdict_name(candidate)) {
            *v = candidate;
            return true;
        }
    }
    return false;
}

void write_ended(const std::string& dir, const std::vector<std::string>& ids) {
    std::string text;
    for (const std::string& id : ids) text += id + "\n";
    if (text.empty()) std::remove(path_of(dir, kEnded).c_str());
    else write_file(path_of(dir, kEnded), text, false);
}

// A mark left by a run that was cut short is a check that ended the app: it moves to the list.
std::vector<std::string> adopt_running_mark(const std::string& dir) {
    std::vector<std::string> ids = lines_of(read_file(path_of(dir, kEnded)));
    const std::vector<std::string> mark = lines_of(read_file(path_of(dir, kRunning)));
    if (!mark.empty()) {
        if (std::find(ids.begin(), ids.end(), mark.front()) == ids.end()) ids.push_back(mark.front());
        write_ended(dir, ids);
        std::remove(path_of(dir, kRunning).c_str());
    }
    return ids;
}

void append_partial(const std::string& dir, const Outcome& o) {
    std::ostringstream line;
    line << o.id << '\t' << o.group << '\t' << o.title << '\t' << verdict_name(o.verdict) << '\t' << static_cast<long long>(o.millis * 1000.0) << '\t'
         << (o.ended_app ? 1 : 0) << '\t' << escape(o.detail) << '\n';
    write_file(path_of(dir, kPartial), line.str(), true);
}

}  // namespace

std::string validate_cases(const std::vector<Case>& cases) {
    std::set<std::string> seen;
    for (const Case& c : cases) {
        if (c.id.empty()) return "a check has no id";
        if (!seen.insert(c.id).second) return "two checks have the id " + c.id;
        if (!c.run) return "the check " + c.id + " has no function";
        if (has_control(c.id) || has_control(c.group) || has_control(c.title)) return "the check " + c.id + " has a tab or a newline in a name";
    }
    return "";
}

std::vector<std::string> ended_cases(const std::string& state_dir) {
    if (state_dir.empty()) return {};
    return adopt_running_mark(state_dir);
}

void forget_ended(const std::string& state_dir, const std::string& id) {
    if (state_dir.empty()) return;
    std::vector<std::string> ids = adopt_running_mark(state_dir);
    if (id.empty()) ids.clear();
    else ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
    write_ended(state_dir, ids);
}

std::vector<Outcome> load_partial(const std::string& state_dir) {
    std::vector<Outcome> out;
    if (state_dir.empty()) return out;
    for (const std::string& line : lines_of(read_file(path_of(state_dir, kPartial)))) {
        const std::vector<std::string> f = split_tabs(line);
        Verdict v;
        if (f.size() != 7 || !parse_verdict(f[3], &v)) continue;  // a line the app was ended in the middle of writing
        Outcome o;
        o.id = f[0];
        o.group = f[1];
        o.title = f[2];
        o.verdict = v;
        o.millis = std::atof(f[4].c_str()) / 1000.0;
        o.ended_app = f[5] == "1";
        o.detail = unescape(f[6]);
        out.push_back(std::move(o));
    }
    return out;
}

std::string load_report(const std::string& state_dir) { return state_dir.empty() ? "" : read_file(path_of(state_dir, kReport)); }

void store_report(const std::string& state_dir, const std::string& text) {
    if (!state_dir.empty()) write_file(path_of(state_dir, kReport), text, false);
}

std::vector<Outcome> run_suite(const std::vector<Case>& cases, const RunOptions& opt) {
    std::vector<Outcome> out;
    const bool keep = !opt.state_dir.empty();
    std::set<std::string> ended;
    if (keep) {
        for (const std::string& id : adopt_running_mark(opt.state_dir)) ended.insert(id);
        write_file(path_of(opt.state_dir, kPartial), "", false);  // a new run starts a new list
    }
    for (size_t i = 0; i < cases.size(); ++i) {
        if (opt.cancelled && opt.cancelled()) break;
        const Case& c = cases[i];
        if (opt.before) opt.before(i, cases.size(), c);
        Outcome o;
        o.id = c.id;
        o.group = c.group;
        o.title = c.title;
        if (ended.count(c.id) && !opt.retry_ended) {
            o.verdict = Verdict::Fail;
            o.ended_app = true;
            o.detail = "The app ended while this check was running in an earlier run (a crash, or the system closed it).\n"
                       "It is not run again by itself; run it from its own button to try once more.";
        } else {
            if (keep) write_file(path_of(opt.state_dir, kRunning), c.id, false);
            const auto started = std::chrono::steady_clock::now();
            try {
                Result r = c.run();
                o.verdict = r.verdict;
                o.detail = std::move(r.detail);
            } catch (const std::exception& e) {
                o.verdict = Verdict::Fail;
                o.detail = std::string("The check threw an exception: ") + e.what();
            } catch (...) {
                o.verdict = Verdict::Fail;
                o.detail = "The check threw something that is not an exception.";
            }
            o.millis = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            if (keep) {
                std::remove(path_of(opt.state_dir, kRunning).c_str());  // it returned
                if (ended.erase(c.id)) forget_ended(opt.state_dir, c.id);
            }
        }
        if (keep) append_partial(opt.state_dir, o);
        out.push_back(o);
        if (opt.after) opt.after(i, out.back());
    }
    return out;
}

std::string format_report(const std::string& header, const std::vector<Outcome>& outcomes, const std::vector<std::string>& ended) {
    std::ostringstream s;
    s << header;
    if (!header.empty() && header.back() != '\n') s << '\n';
    s << '\n';
    for (const Outcome& o : outcomes) {
        char ms[32];
        if (o.ended_app) std::snprintf(ms, sizeof ms, "not run");
        else if (o.millis < 1.0) std::snprintf(ms, sizeof ms, "<1 ms");
        else std::snprintf(ms, sizeof ms, "%.0f ms", o.millis);
        s << '[' << verdict_name(o.verdict) << "] " << o.id << " - " << o.title << "  (" << ms << ")\n";
        for (const std::string& line : lines_of(o.detail)) s << "       " << line << '\n';
    }
    s << "\nResult: " << format_counts(count(outcomes)) << '\n';
    if (!ended.empty()) {
        s << "Ended the app in an earlier run:";
        for (const std::string& id : ended) s << ' ' << id;
        s << '\n';
    }
    return s.str();
}

}  // namespace via::app::dev
