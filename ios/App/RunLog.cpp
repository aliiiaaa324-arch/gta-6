#include "RunLog.h"

#include "AppName.h"
#include "GameFolder.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>
#include <vector>

namespace via::app {

namespace {

struct Active {
    bool on = false;
    std::string dir;
    int saved_out = -1;
    int saved_err = -1;
    uint32_t pid = 0;
    std::thread watcher;
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
};

std::mutex g_mu;  // begin / end
Active g_active;
std::atomic<uint64_t> g_cap{64ull << 20};

std::string join(const std::string& dir, const char* name) { return dir + "/" + name; }

std::string now_utc() {
    const time_t t = time(nullptr);
    struct tm tm;
    gmtime_r(&t, &tm);
    char b[32];
    std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return b;
}

bool write_all(int fd, const std::string& s) {
    size_t off = 0;
    while (off < s.size()) {
        const ssize_t n = ::write(fd, s.data() + off, s.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return true;
}

bool write_file(const std::string& path, const std::string& text) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    const bool ok = write_all(fd, text);
    ::close(fd);
    return ok;
}

bool read_file(const std::string& path, std::string* out) {
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    char b[4096];
    out->clear();
    for (;;) {
        const ssize_t n = ::read(fd, b, sizeof b);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        out->append(b, static_cast<size_t>(n));
    }
    ::close(fd);
    return true;
}

// "key=<unsigned>" from a small file; false when absent.
bool field(const std::string& text, const char* key, long long* value) {
    const std::string k = std::string(key) + "=";
    size_t p = 0;
    while (p < text.size()) {
        const size_t e = text.find('\n', p);
        const std::string line = text.substr(p, e == std::string::npos ? std::string::npos : e - p);
        if (line.compare(0, k.size(), k) == 0) {
            char* end = nullptr;
            const long long v = std::strtoll(line.c_str() + k.size(), &end, 10);
            if (end == line.c_str() + k.size()) return false;
            *value = v;
            return true;
        }
        if (e == std::string::npos) break;
        p = e + 1;
    }
    return false;
}

// The newest "title exited with code N" in `tail`.
bool title_exit_code(const std::string& tail, int* code) {
    static const char kKey[] = "title exited with code ";
    size_t pos = tail.rfind(kKey);
    if (pos == std::string::npos) return false;
    pos += sizeof kKey - 1;
    char* end = nullptr;
    const long v = std::strtol(tail.c_str() + pos, &end, 10);
    if (end == tail.c_str() + pos) return false;
    *code = static_cast<int>(v);
    return true;
}

void watch_size() {
    std::unique_lock<std::mutex> l(g_active.mu);
    while (!g_active.stop) {
        g_active.cv.wait_for(l, std::chrono::milliseconds(250));
        if (g_active.stop) break;
        struct stat st;
        if (::fstat(2, &st) == 0 && static_cast<uint64_t>(st.st_size) > g_cap.load()) {
            // The log was opened with O_APPEND, so what is written after the cut starts at the new end, the beginning.
            if (::ftruncate(2, 0) == 0) {
                const std::string note = "[log] this log passed " + std::to_string(g_cap.load() >> 20) +
                                         " MiB: the older lines were dropped, the newest are below\n";
                (void)!::write(2, note.data(), note.size());
            }
        }
    }
}

}  // namespace

std::string run_log_path(const std::string& dir) { return join(dir, "engine.log"); }

void run_log_set_cap_for_test(uint64_t bytes) { g_cap.store(bytes ? bytes : (64ull << 20)); }

bool run_log_begin(const std::string& dir, const std::string& header, std::string* error) {
    std::lock_guard<std::mutex> lock(g_mu);
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (g_active.on) return fail("a run is already being logged");
    if (::mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST) return fail("cannot make " + dir + ": " + std::strerror(errno));

    const std::string log = join(dir, "engine.log"), prev = join(dir, "engine.log.1");
    struct stat st;
    if (::stat(log.c_str(), &st) == 0) ::rename(log.c_str(), prev.c_str());  // keeps the run before this one
    ::unlink(join(dir, "engine.result").c_str());

    const uint32_t pid = static_cast<uint32_t>(::getpid());
    const std::string started = now_utc();
    if (!write_file(join(dir, "engine.run"), "pid=" + std::to_string(pid) + "\nstarted=" + started + "\n"))
        return fail(std::string("cannot write the run marker in ") + dir + ": " + std::strerror(errno));

    const int fd = ::open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
    if (fd < 0) {
        const std::string why = std::string("cannot open ") + log + ": " + std::strerror(errno);
        ::unlink(join(dir, "engine.run").c_str());
        return fail(why);
    }
    std::string head = "=== " VIA_APP_NAME " engine log ===\nstarted: " + started + "\npid: " + std::to_string(pid) + "\n";
    head += header;
    if (head.empty() || head.back() != '\n') head += '\n';
    head += "=== the engine's output follows ===\n";
    write_all(fd, head);

    std::fflush(stdout);
    std::fflush(stderr);
    g_active.saved_out = ::dup(1);
    g_active.saved_err = ::dup(2);
    ::dup2(fd, 1);
    ::dup2(fd, 2);
    ::close(fd);
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // a crash must not take the last lines with it

    g_active.on = true;
    g_active.dir = dir;
    g_active.pid = pid;
    g_active.stop = false;
    g_active.watcher = std::thread(watch_size);
    return true;
}

void run_log_end(int exit_code) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_active.on) return;
    {
        std::lock_guard<std::mutex> l(g_active.mu);
        g_active.stop = true;
    }
    g_active.cv.notify_all();
    if (g_active.watcher.joinable()) g_active.watcher.join();

    const std::string line = "[app] the engine returned " + std::to_string(exit_code) + "\n";
    std::fflush(stdout);
    std::fflush(stderr);
    (void)!::write(2, line.data(), line.size());
    if (g_active.saved_out >= 0) {
        ::dup2(g_active.saved_out, 1);
        ::close(g_active.saved_out);
    }
    if (g_active.saved_err >= 0) {
        ::dup2(g_active.saved_err, 2);
        ::close(g_active.saved_err);
    }
    g_active.saved_out = g_active.saved_err = -1;
    write_file(join(g_active.dir, "engine.result"),
               "pid=" + std::to_string(g_active.pid) + "\nexit=" + std::to_string(exit_code) + "\n");
    ::unlink(join(g_active.dir, "engine.run").c_str());
    g_active.on = false;
}

std::string run_log_read_tail(const std::string& dir, size_t max_bytes) {
    const int fd = ::open(run_log_path(dir).c_str(), O_RDONLY);
    if (fd < 0) return {};
    struct stat st;
    if (::fstat(fd, &st) != 0) {
        ::close(fd);
        return {};
    }
    const uint64_t size = static_cast<uint64_t>(st.st_size);
    const uint64_t start = size > max_bytes ? size - max_bytes : 0;
    std::string out(static_cast<size_t>(size - start), '\0');
    size_t got = 0;
    while (got < out.size()) {
        const ssize_t n = ::pread(fd, &out[got], out.size() - got, static_cast<off_t>(start + got));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        got += static_cast<size_t>(n);
    }
    ::close(fd);
    out.resize(got);
    if (start > 0) {  // begin at a line start
        const size_t nl = out.find('\n');
        out = nl == std::string::npos ? std::string() : out.substr(nl + 1);
    }
    return out;
}

RunLogState run_log_state(const std::string& dir, uint32_t own_pid, size_t max_lines) {
    RunLogState s;
    struct stat st;
    if (::stat(run_log_path(dir).c_str(), &st) != 0) return s;
    s.log_bytes = static_cast<uint64_t>(st.st_size);

    // The last lines, from a window at the end of the file.
    const std::string window = run_log_read_tail(dir, 256 * 1024);
    if (max_lines > 0) {
        size_t i = window.size();
        if (i && window[i - 1] == '\n') --i;
        size_t newlines = 0;
        while (i > 0) {
            if (window[i - 1] == '\n' && ++newlines == max_lines) break;
            --i;
        }
        s.tail = window.substr(i);
    }

    // The header, at the start of the file, says when the run began.
    {
        const int fd = ::open(run_log_path(dir).c_str(), O_RDONLY);
        if (fd >= 0) {
            char head[1024];
            const ssize_t n = ::pread(fd, head, sizeof head - 1, 0);
            ::close(fd);
            if (n > 0) {
                const std::string h(head, static_cast<size_t>(n));
                const size_t p = h.find("\nstarted: ");
                if (p != std::string::npos) {
                    const size_t e = h.find('\n', p + 1);
                    s.started = h.substr(p + 10, e == std::string::npos ? std::string::npos : e - (p + 10));
                }
                s.frame_test = h.find(std::string("\n") + kFrameTestLine) != std::string::npos;
            }
        }
    }

    std::string marker;
    long long pid = 0, code = 0;
    if (read_file(join(dir, "engine.run"), &marker)) {
        if (field(marker, "pid", &pid)) s.pid = static_cast<uint32_t>(pid);
        if (s.pid == own_pid && own_pid != 0) {
            s.kind = RunLogState::Kind::Running;
            return s;
        }
        int title_code = 0;
        if (title_exit_code(s.tail, &title_code)) {
            s.kind = RunLogState::Kind::EndedByTitle;
            s.exit_code = title_code;
        } else {
            s.kind = RunLogState::Kind::EndedTheApp;
        }
        return s;
    }
    std::string result;
    if (read_file(join(dir, "engine.result"), &result) && field(result, "exit", &code)) {
        s.kind = RunLogState::Kind::Returned;
        s.exit_code = static_cast<int>(code);
        if (field(result, "pid", &pid)) s.pid = static_cast<uint32_t>(pid);
    }
    return s;  // a log without a marker or a result: nothing is claimed about it
}

namespace {

// Where the game's executable 1.0.2.1 stops itself, and what leads there: from the runs on a Mac (d3d12_metal/STATUS.md) and from the
// troubleshooting guide of Mandy (GPL-3.0-or-later), which runs the same executable.
struct KnownStop {
    uint64_t at;
    const char* headline;
    const char* detail;
    RunEnd::Cause cause;
};
using Cause = RunEnd::Cause;
constexpr const char* kCannotOpen = "The game cannot open its files";
constexpr const char* kPutRight = "appdata0.rpf is missing, renamed or damaged. Put it right from your own copy of the game.";
constexpr const char* kDamaged = "A file of the game is damaged";
constexpr const char* kCutShort = "One of the .rpf files is cut short or partly empty, as after a copy that was interrupted. Add the game again from your own copy.";
constexpr const char* kStoodStill = "The game stood still for 30 seconds and ended itself";
constexpr const char* kShaders = "Mostly that is a long preparation of shaders. Play again: what is prepared is kept.";
constexpr KnownStop kStops[] = {
    {0x2237178, kCannotOpen, kPutRight, Cause::Files},
    {0x2237320, kCannotOpen, kPutRight, Cause::Files},
    {0x3e42541, "A file of the game is missing", "data/ttdb/graphics/ttdb_graphics.ttpf is not in the game's folder. Add it from your own copy of the game.", Cause::Files},
    {0x1ce6e13, kDamaged, kCutShort, Cause::Files},
    {0x29defb1, kDamaged, kCutShort, Cause::Files},
    {0x19f4f58, "No room for the game's graphics memory", "iOS gave this app too few addresses. It has to be signed with a profile that has Extended Virtual Addressing.", Cause::Unknown},
    {0x2473e88, "The picture needs more memory than the game has for it", "Set Game graphics to Lightest in the Settings and play again.", Cause::Memory},
    {0x2474606, "The graphics part stopped answering", "A frame took too long, or the memory ran out. Set Game graphics to Lightest in the Settings and play again.", Cause::Gpu},
    {0x2279daa, "The game waited for data that did not come", "The memory for loaded parts was full. Give Streaming memory more under Settings, Advanced, or choose fewer people and cars.", Cause::StoodStill},
    {0x2215c35, kStoodStill, kShaders, Cause::StoodStill},
    {0x23cf683, kStoodStill, kShaders, Cause::StoodStill},
    {0x4e9b54a, "The game stopped at a place known from the Mac", "Its cause is not found yet, and it does not come every time. Play again.", Cause::Crash},
};

// The newest line of `log` that has `key` in it, from the key on; `after` is where the next line begins.
std::string last_line_from(const std::string& log, const char* key, size_t* after = nullptr) {
    const size_t at = log.rfind(key);
    if (at == std::string::npos) return {};
    const size_t end = std::min(log.find('\n', at), log.size());
    if (after) *after = std::min(end + 1, log.size());
    return log.substr(at, end - at);
}

// Which it is of what kPutRight names, when the log still has its head with the files that were there at the start.
RunEnd cannot_open(const std::string& log) {
    constexpr const char* kFile = "appdata0.rpf ";
    const std::string files = last_line_from(log, kStartFilesLine);
    const size_t at = files.find(kFile);
    if (at == std::string::npos) return {kCannotOpen, kPutRight, Cause::Files};
    const uint64_t bytes = std::strtoull(files.c_str() + at + std::strlen(kFile), nullptr, 10);
    if (!bytes) return {"A file of the game is missing", "appdata0.rpf was not in the game's folder. Add it from your own copy of the game.", Cause::Files};
    char size[32];
    std::snprintf(size, sizeof size, bytes < 1000000 ? "%.3f MB" : "%.1f MB", static_cast<double>(bytes) / 1e6);
    return {kCannotOpen, std::string("appdata0.rpf is there (") + size + "), but the game cannot read it: it is damaged, or its copy was cut short. Copy it again from your own copy of the game.", Cause::Files};
}

// shims_core/src/file_system.cpp: what the game asked for last and did not get. It need not be the reason: some files are only looked for.
std::string not_found(const std::string& log) {
    constexpr const char* kKey = "the title asked for a file that is not there: ";
    const std::string line = last_line_from(log, kKey);
    return line.empty() ? "" : " The last file it did not find: " + line.substr(std::strlen(kKey)) + ".";
}

// The files that the head of the log calls missing: "a.rpf, b.dll".
std::string missing_files(const std::string& log) {
    constexpr const char* kMissing = " missing";
    const std::string files = last_line_from(log, kStartFilesLine) + ", ";
    std::string out;
    for (size_t from = std::strlen(kStartFilesLine), to; from < files.size() && (to = files.find(", ", from)) != std::string::npos; from = to + 2) {
        const std::string one = files.substr(from, to - from);
        if (const size_t at = one.rfind(kMissing); at != std::string::npos && at + std::strlen(kMissing) == one.size()) out += (out.empty() ? "" : ", ") + one.substr(0, at);
    }
    return out;
}

}  // namespace

RunEnd run_end(const std::string& log) {
    // seh/src/dispatch.cpp: "[seh] FATAL: WHY: exception 0xCODE NAME flags 0x0 at 0xPC (MODULE+0xOFFSET), thread N"
    if (const std::string line = last_line_from(log, "] FATAL: "); !line.empty()) {
        const std::string report = log.substr(log.rfind("] FATAL: "));
        // An address outside the game's code is "(not guest code)". Who went there is the next of the stack: "[seh]     #1  0xPC (MODULE+0xOFFSET)"
        const std::string at = line.find("(not guest code)") == std::string::npos ? line : last_line_from(report, "]     #1 ");
        const size_t code = line.find("exception 0x"), plus = at.find("+0x"), open = at.rfind('(', plus), close = at.find(')', plus);
        if (code == std::string::npos || plus == std::string::npos || open == std::string::npos || close == std::string::npos) return {"The engine stopped itself", line.substr(9)};
        const std::string module = at.substr(open + 1, plus - open - 1), place = at.substr(open + 1, close - open - 1);
        const uint64_t offset = std::strtoull(at.c_str() + plus + 1, nullptr, 16);
        if (module.size() > 4 && module.compare(module.size() - 4, 4, ".exe") == 0)
            for (const KnownStop& s : kStops)
                if (s.at == offset) return std::strcmp(s.headline, kCannotOpen) == 0 ? cannot_open(log) : RunEnd{s.headline, s.detail, s.cause};
        if (const std::string missing = missing_files(log); !missing.empty())
            return {"Files of the game are missing", "It stopped at " + place + ". These were not in its folder: " + missing + ". Add them from your own copy of the game.", Cause::Files};
        constexpr const char* kCalled = "execute (DEP) at address ";
        if (const std::string to = last_line_from(report, kCalled); !to.empty())
            return {"The game called something that is not there", "From " + place + " to " + to.substr(std::strlen(kCalled)) + "." + not_found(log) + " The cause of this one is not known yet: share the log.", Cause::Crash};
        const uint64_t what = std::strtoull(line.c_str() + code + 10, nullptr, 16);
        return {what == 0x80000003 ? "The game stopped itself" : what == 0xc0000005 ? "The game used memory that is not there" : "The game stopped with an error",
                "At " + place + "." + not_found(log) + " The cause of this one is not known yet: share the log.", what == 0x80000003 ? Cause::Unknown : Cause::Crash};
    }
    // Metal's own check of a call: "-[Class method]:LINE: failed assertion `WHAT", further lines, and "'"
    size_t next = 0;
    if (std::string line = last_line_from(log, "failed assertion `", &next); !line.empty()) {
        std::string what = line.substr(18);
        for (int more = 0; more < 3 && next < log.size() && log[next] != '\''; ++more) {
            const size_t end = std::min(log.find('\n', next), log.size());
            what += ". " + log.substr(next, end - next);
            next = std::min(end + 1, log.size());
        }
        return {"The phone's GPU refused something", what, Cause::Gpu};
    }
    // metal/src/mtl_queue.mm: work that never ended, and work the GPU failed
    if (!last_line_from(log, "past GTA6RT_METAL_CB_ABORT_MS").empty())
        return {"The phone's GPU stopped answering", "Its work did not end. Restart the iPhone, set Game graphics to Lightest and play again.", Cause::Gpu};
    if (std::string line = last_line_from(log, "Metal stopped running this process's work (code "); !line.empty()) {
        const int code = std::atoi(line.c_str() + 48);
        const std::string next = " Close the app, set Game graphics to Lightest and play again.";
        return {"The phone's GPU ended the game's work", code == 2   ? "A frame took longer than iOS allows." + next
                                                         : code == 8 ? "There was not enough memory for a frame." + next
                                                                     : "Metal's code " + std::to_string(code) + ". Share the log." + next,
                code == 8 ? Cause::Memory : Cause::Gpu};
    }
    // d3d12_metal/shims/d3d12_metal_device.cpp end_run(): "WHY (DETAIL): ending the run (exit N)"
    if (std::string line = last_line_from(log, "process footprint over GTA6RT_METAL_FOOTPRINT_CAP_MB ("); line.find(": ending the run") != line.npos) {
        const std::string held = line.substr(line.find('(') + 1, line.find(',') - line.find('(') - 1);
        return {"The memory ran out", "The app held " + held + ", all that iOS gives it, and stopped before iOS would have closed it. Close other apps before you play.", Cause::Memory};
    }
    if (!last_line_from(log, "the Metal device was lost (").empty()) return {"The phone's GPU stopped answering", "The log tells after what. Share it.", Cause::Gpu};
    if (std::string line = last_line_from(log, "[host] fatal signal "); !line.empty()) return {"The engine crashed", line.substr(7), Cause::Crash};

    // host/src/governor: "[gov] memory +30s (WHERE): footprint 11800 MiB (budget 12000, 98%), ..."
    const std::string memory = last_line_from(log, "[gov] memory +");
    const size_t held = memory.find("footprint "), budget = memory.find("(budget ", held);
    if (budget == std::string::npos) return {};
    const size_t comma = memory.find(", ", budget);
    const std::string mib = memory.substr(held + 10, budget - held - 11);
    const bool full = comma != std::string::npos && std::atoi(memory.c_str() + comma + 2) >= 85;
    return {"", full ? "iOS probably closed it for its memory: it held " + mib + " at the last report, close to the limit. Close other apps, set Game graphics to Lightest and play again."
                     : "The log gives no reason, so iOS probably closed it, mostly for memory. It held " + mib + " at the last report.",
            full ? Cause::Memory : Cause::Unknown};
}

bool ended_badly(const RunLogState& s) {
    using K = RunLogState::Kind;
    return s.kind == K::EndedTheApp || ((s.kind == K::EndedByTitle || s.kind == K::Returned) && s.exit_code != 0);
}

std::string run_log_summary(const RunLogState& s) {
    using K = RunLogState::Kind;
    switch (s.kind) {
        case K::NeverRun: return "No engine run recorded yet";
        case K::Running: return "The engine is running now";
        case K::Returned:
            return s.exit_code == 0 ? "The engine returned with status 0" : "The engine returned with status " + std::to_string(s.exit_code);
        case K::EndedByTitle: return "The title ended itself with code " + std::to_string(s.exit_code) + ", which closes the app";
        case K::EndedTheApp: return "The last run ended the app without the title saying so";
    }
    return {};
}

}  // namespace via::app
