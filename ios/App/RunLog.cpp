#include "RunLog.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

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
    std::string head = "=== GTA VI Port engine log ===\nstarted: " + started + "\npid: " + std::to_string(pid) + "\n";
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
