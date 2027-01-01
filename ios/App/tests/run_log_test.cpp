// Host test of RunLog.cpp: what is printed while a run is logged ends up in the file (stdout unbuffered too), the files tell a
// finished run from one that ended the app, the run before is kept, a runaway log is cut back, and stdout/stderr come back.
#include "../RunLog.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

using namespace via::app;
using Kind = RunLogState::Kind;

static int g_checks = 0;
static std::vector<std::string> g_failures;  // printed at the end: stdout and stderr belong to the log while a run is logged
#define CHECK(c) do { ++g_checks; if (!(c)) g_failures.push_back("line " + std::to_string(__LINE__) + ": " #c); } while (0)

static std::string slurp(const std::string& path) {
    std::string out;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return out;
    char b[4096];
    size_t n;
    while ((n = std::fread(b, 1, sizeof b, f)) > 0) out.append(b, n);
    std::fclose(f);
    return out;
}

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

static uint64_t size_of(const std::string& path) {
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 ? static_cast<uint64_t>(st.st_size) : 0;
}

static void test_run_end() {
    const auto seh = [](const char* code, const char* where) {
        return std::string("[rt] a line before\n[seh] FATAL: unhandled exception: exception ") + code + " flags 0x0 at 0x143e42541 (" + where +
               "), thread 77\n[seh]   stack (2 frames, .pdata walk):\n[seh]     #0  0x143e42541 (" + where + ")\n[host] fatal signal 6 (Abort trap: 6) addr=0x0\n";
    };
    RunEnd e = run_end(seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x3e42541"));
    CHECK(e.headline == "A file of the game is missing" && has(e.detail, "ttdb_graphics.ttpf"));
    e = run_end(seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x2237320"));
    CHECK(e.headline == "The game cannot open its files" && has(e.detail, "missing, renamed or damaged"));
    const auto with = [&](const char* files) { return run_end("start files: shaders.rpf 5 bytes, " + std::string(files) + "\n" + seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x2237178")); };
    e = with("appdata0.rpf missing, data/x 7 bytes");
    CHECK(e.headline == "A file of the game is missing" && has(e.detail, "appdata0.rpf was not in the game's folder") && e.cause == RunEnd::Cause::Files);
    e = with("appdata0.rpf 2500000 bytes, data/x missing");
    CHECK(e.headline == "The game cannot open its files" && has(e.detail, "is there (2.5 MB)") && has(with("appdata0.rpf 1500 bytes").detail, "(0.002 MB)"));
    e = run_end("[fs] the title asked for a file that is not there: G:\\audio.rpf\n" + seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x1234"));
    CHECK(e.detail.find("did not find: G:\\audio.rpf.") != std::string::npos);
    e = run_end(seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x1234"));
    CHECK(e.headline == "The game stopped itself" && has(e.detail, "At game_scarlett_master.exe+0x1234."));
    e = run_end("start files: shaders.rpf 5 bytes, appdata0.rpf missing, data/x 7 bytes, msvcp140.dll missing\n" + seh("0xc0000005 EXCEPTION_ACCESS_VIOLATION", "game_scarlett_master.exe+0x1234"));
    CHECK(e.headline == "Files of the game are missing" && has(e.detail, "It stopped at game_scarlett_master.exe+0x1234. These were not in its folder: appdata0.rpf, msvcp140.dll. Add") && e.cause == RunEnd::Cause::Files);
    e = run_end("start files: shaders.rpf 5 bytes, appdata0.rpf 6 bytes\n" + seh("0xc0000005 EXCEPTION_ACCESS_VIOLATION", "game_scarlett_master.exe+0x1234"));
    CHECK(e.headline == "The game used memory that is not there");
    e = run_end(seh("0xc0000005 EXCEPTION_ACCESS_VIOLATION", "helper.dll+0x3e42541"));  // the known places are the executable's
    CHECK(e.headline == "The game used memory that is not there" && has(e.detail, "At helper.dll+0x3e42541."));
    const std::string nowhere = "[seh] FATAL: unhandled exception: exception 0xc0000005 EXCEPTION_ACCESS_VIOLATION flags 0x0 at 0x0 (not guest code), thread 77\n"
                                "[seh]   param[0] = 0x8\n[seh]   param[1] = 0x0\n[seh]   execute (DEP) at address 0x0\n[seh]   stack (3 frames, .pdata walk):\n[seh]     #0  0x0 (not guest code)\n";
    e = run_end(nowhere + "[seh]     #1  0x140001234 (game_scarlett_master.exe+0x1234)\n[seh]     #2  0x140005678 (game_scarlett_master.exe+0x5678)\n");
    CHECK(e.headline == "The game called something that is not there" && e.detail.rfind("From game_scarlett_master.exe+0x1234 to 0x0. ", 0) == 0 && e.cause == RunEnd::Cause::Crash);
    e = run_end(nowhere + "[host] fatal signal 6 (Abort trap: 6)\n");  // nobody on the stack
    CHECK(e.headline == "The engine stopped itself" && has(e.detail, "at 0x0 (not guest code)"));
    e = run_end("[seh] FATAL: it was continued (STATUS_NONCONTINUABLE_EXCEPTION): exception 0xe0000001 flags 0x1 at 0x140001234 (helper.dll+0x1234), thread 7\n");
    CHECK(has(e.detail, "At helper.dll+0x1234."));
    e = run_end("[isa] FATAL: no room for 512 KiB of code memory after 900 ms\n");
    CHECK(e.headline == "The engine stopped itself" && e.detail == "no room for 512 KiB of code memory after 900 ms");

    e = run_end("[rt] x\n-[MTLThing validate]:14: failed assertion `Texture Descriptor Validation\nthis kind is not supported on this device\n'\n[d3m-crash] SIGABRT on thread 1\n"
                "[host] fatal signal 6 (Abort trap: 6)\n");
    CHECK(e.headline == "The phone's GPU refused something" && e.detail == "Texture Descriptor Validation. this kind is not supported on this device");
    e = run_end("[metal] command buffer 7 failed (own error): code 2: Caused GPU Timeout Error; GPU time 5000 ms\n[metal] Metal stopped running this process's work (code 2); every later submission answers device_lost\n[host] fatal signal 6 (Abort trap: 6)\n");
    CHECK(e.headline == "The phone's GPU ended the game's work" && e.detail.rfind("A frame took longer than iOS allows. Close", 0) == 0);
    e = run_end("[metal] Metal stopped running this process's work (code 3); every");
    CHECK(e.detail.rfind("Metal's code 3.", 0) == 0);
    e = run_end("[metal] command buffer 9 has run 45010 ms without completing, past GTA6RT_METAL_CB_ABORT_MS 45000: ending the process before the GPU watchdog does: x\n");
    CHECK(e.headline == "The phone's GPU stopped answering");
    e = run_end("a\n[host] fatal signal 11 (Segmentation fault: 11) addr=0x10 pc=0x1");  // cut off in the middle of a line
    CHECK(e.headline == "The engine crashed" && e.detail == "fatal signal 11 (Segmentation fault: 11) addr=0x10 pc=0x1");

    const std::string gov = "[gov] memory +30s (world): footprint 9000 MiB (budget 12000, 75%), resident 1\n";
    e = run_end(gov);
    CHECK(e.headline.empty() && has(e.detail, "held 9000 MiB") && !has(e.detail, "close to the limit"));
    e = run_end(gov + "[gov] memory +60s (world): footprint 11800 MiB (budget 12000, 98%), resident 1\n[rt] more\n");
    CHECK(e.headline.empty() && has(e.detail, "held 11800 MiB") && has(e.detail, "close to the limit"));
    e = run_end("[rt] nothing special\n");
    CHECK(e.headline.empty() && e.detail.empty());
    CHECK(e.cause == RunEnd::Cause::Unknown);
    e = run_end("[rt] d3d12-metal: process footprint over GTA6RT_METAL_FOOTPRINT_CAP_MB (6401 MiB, cap 6355 MiB): ending the run (exit 4)\n[rt] report\n");
    CHECK(e.headline == "The memory ran out" && has(e.detail, "The app held 6401 MiB, all") && e.cause == RunEnd::Cause::Memory);
    e = run_end("env: GTA6RT_METAL_FOOTPRINT_CAP_MB=6355\n[rt] d3d12-metal: the Metal device was lost (at a commit): ending the run (exit 3)\n");
    CHECK(e.headline == "The phone's GPU stopped answering" && e.cause == RunEnd::Cause::Gpu);
    CHECK(run_end(seh("0xc0000005 EXCEPTION_ACCESS_VIOLATION", "game_scarlett_master.exe+0x10")).cause == RunEnd::Cause::Crash);
    CHECK(run_end(seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x2237320")).cause == RunEnd::Cause::Files);
    CHECK(run_end(seh("0x80000003 EXCEPTION_BREAKPOINT", "game_scarlett_master.exe+0x2215c35")).cause == RunEnd::Cause::StoodStill);
    CHECK(run_end(gov).cause == RunEnd::Cause::Unknown && run_end(gov + "[gov] memory +60s (world): footprint 11800 MiB (budget 12000, 98%), resident 1\n").cause == RunEnd::Cause::Memory);
}

int main() {
    test_run_end();
    // $TMPDIR (the Simulator and macOS set it; iOS has no /tmp for apps), else /tmp.
    const char* base = std::getenv("TMPDIR");
    std::string tmpl_s = std::string(base && *base ? base : "/tmp");
    if (tmpl_s.back() != '/') tmpl_s += '/';
    tmpl_s += "run_log_test_XXXXXX";
    std::vector<char> tmpl_buf(tmpl_s.begin(), tmpl_s.end());
    tmpl_buf.push_back('\0');
    char* tmpl = tmpl_buf.data();
    if (!mkdtemp(tmpl)) return 2;
    const std::string dir = std::string(tmpl) + "/engine-log";  // does not exist yet: begin makes it
    const uint32_t me = static_cast<uint32_t>(::getpid());

    // ---- nothing yet
    {
        const RunLogState s = run_log_state(dir, me);
        CHECK(s.kind == Kind::NeverRun && s.tail.empty());
        CHECK(run_log_summary(s) == "No engine run recorded yet");
        CHECK(run_log_read_tail(dir, 1000).empty());
        run_log_end(5);  // no-op without a begin
    }

    // ---- a run that returns
    struct stat before_err;
    ::fstat(2, &before_err);
    std::string error;
    CHECK(run_log_begin(dir, "device: test phone\npackage: /x/y\n", &error));
    CHECK(error.empty());
    {
        std::string again;
        CHECK(!run_log_begin(dir, "", &again) && has(again, "already"));
    }
    std::fprintf(stderr, "[rt] first line on stderr\n");
    std::printf("stdout without a newline");  // unbuffered: in the file before anything flushes it
    std::fprintf(stderr, "\n[gov] memory +1s footprint 4100 MiB\n");
    {
        const std::string log = slurp(run_log_path(dir));
        CHECK(has(log, "=== Leonida engine log ==="));
        CHECK(has(log, "device: test phone") && has(log, "package: /x/y"));
        CHECK(has(log, "=== the engine's output follows ==="));
        CHECK(has(log, "[rt] first line on stderr"));
        CHECK(has(log, "stdout without a newline"));
        CHECK(has(log, "[gov] memory +1s footprint 4100 MiB"));
        const RunLogState s = run_log_state(dir, me);
        CHECK(s.kind == Kind::Running && s.pid == me);
        CHECK(s.started.size() == 20 && s.started.back() == 'Z');  // 2026-12-17T12:00:00Z
        CHECK(has(s.tail, "[gov] memory"));
        CHECK(run_log_summary(s) == "The engine is running now");
    }
    run_log_end(7);
    {
        const RunLogState s = run_log_state(dir, me);
        CHECK(s.kind == Kind::Returned && s.exit_code == 7 && s.pid == me);
        CHECK(has(s.tail, "[app] the engine returned 7"));
        CHECK(run_log_summary(s) == "The engine returned with status 7");
        struct stat after_err;
        ::fstat(2, &after_err);
        CHECK(before_err.st_ino == after_err.st_ino && before_err.st_dev == after_err.st_dev);  // stderr is back where it was
        struct stat marker;
        CHECK(::stat((dir + "/engine.run").c_str(), &marker) != 0);  // the marker is gone
    }
    // After the run, what is printed no longer reaches the log.
    const uint64_t size_after = size_of(run_log_path(dir));
    std::fprintf(stderr, "this goes to the real stderr\n");
    CHECK(size_of(run_log_path(dir)) == size_after);
    const std::string first_run = slurp(run_log_path(dir));

    // ---- a run that ends the app (no run_log_end), seen from the next launch (another pid)
    CHECK(run_log_begin(dir, "device: test phone\n", &error));
    CHECK(slurp(dir + "/engine.log.1") == first_run);  // the run before is kept
    CHECK(!has(slurp(run_log_path(dir)), "first line on stderr"));  // and the new log starts fresh
    std::fprintf(stderr, "[rt] about to crash\n");
    {
        const RunLogState s = run_log_state(dir, me + 1);
        CHECK(s.kind == Kind::EndedTheApp && s.pid == me);
        CHECK(has(s.tail, "[rt] about to crash"));
        CHECK(run_log_summary(s) == "The last run ended the app without the title saying so");
    }
    // ... and one where the title ended itself: the host prints its exit line, then the process goes.
    std::fprintf(stderr, "[rt] title exited with code -1073741819 (0xc0000005) after 12.50 s\n");
    {
        const RunLogState s = run_log_state(dir, me + 1);
        CHECK(s.kind == Kind::EndedByTitle && s.exit_code == -1073741819);
        CHECK(has(run_log_summary(s), "ended itself with code -1073741819"));
    }
    // The same files read by the process that wrote them still say "running".
    CHECK(run_log_state(dir, me).kind == Kind::Running);

    // ---- the last lines, and the tail for copying
    for (int i = 0; i < 100; ++i) std::fprintf(stderr, "line %03d\n", i);
    {
        const RunLogState s = run_log_state(dir, me + 1, 5);
        size_t lines = 0;
        for (char c : s.tail) lines += c == '\n';
        CHECK(lines == 5);
        CHECK(has(s.tail, "line 099\n") && has(s.tail, "line 095\n") && !has(s.tail, "line 094"));
        CHECK(run_log_state(dir, me + 1, 0).tail.empty());
        const std::string t = run_log_read_tail(dir, 64);
        CHECK(!t.empty() && t.size() <= 64 && t.back() == '\n');
        CHECK(t.compare(0, 5, "line ") == 0);  // starts at a line start
        CHECK(run_log_read_tail(dir, 10 * 1024 * 1024) == slurp(run_log_path(dir)));
    }

    // ---- a runaway log is cut back to its newest part
    run_log_set_cap_for_test(64 * 1024);
    for (int i = 0; i < 1500; ++i) std::fprintf(stderr, "filler %04d ........................................................................\n", i);
    for (int wait = 0; wait < 40 && size_of(run_log_path(dir)) > 64 * 1024; ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    std::fprintf(stderr, "newest line after the cut\n");
    {
        const std::string log = slurp(run_log_path(dir));
        CHECK(log.size() < 64 * 1024);
        CHECK(has(log, "the older lines were dropped"));
        CHECK(has(log, "newest line after the cut"));
        CHECK(!has(log, "filler 0000"));
    }
    run_log_set_cap_for_test(0);
    run_log_end(0);
    CHECK(run_log_state(dir, me + 1).kind == Kind::Returned);

    // ---- a run of the frame test is told from one of the game
    CHECK(!run_log_state(dir, me + 1).frame_test);
    CHECK(run_log_begin(dir, std::string(kFrameTestLine) + "device: test phone\n", &error));
    CHECK(run_log_state(dir, me + 1).frame_test && !run_log_state(dir, me + 1).started.empty());
    run_log_end(0);

    // ---- a directory that cannot be made
    {
        std::string why;
        const std::string blocked = std::string(tmpl) + "/engine-log/engine.log/inside";  // under a regular file
        CHECK(!run_log_begin(blocked, "", &why) && !why.empty());
        CHECK(!has(slurp(run_log_path(dir)), "inside"));
    }

    // ---- results (stdout and stderr are the real ones again here)
    std::printf("%d checks, %zu failed\n", g_checks, g_failures.size());
    for (const std::string& f : g_failures) std::printf("FAIL %s\n", f.c_str());
    for (const char* name : {"engine.log", "engine.log.1", "engine.run", "engine.result"}) ::unlink((dir + "/" + name).c_str());
    ::rmdir(dir.c_str());
    ::rmdir(tmpl);
    return g_failures.empty() ? 0 : 1;
}
