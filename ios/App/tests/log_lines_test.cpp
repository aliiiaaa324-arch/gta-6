// Host test of LogLines.cpp: the severity of the lines the engine and its libraries really print, lines cut out of any pieces of
// bytes, the store that never loses an error to a flood of ordinary output, and the reader of a growing, replaced or cut log file.
#include "../LogLines.h"

#include <fcntl.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace via::app;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

struct Case {
    const char* line;
    LogLevel level;
};
static constexpr LogLevel I = LogLevel::Info, W = LogLevel::Warning, E = LogLevel::Error;

static const Case kCases[] = {
    // ---- the engine says that something failed
    {"FATAL: 0x140012345: exception 0xc0000005 EXCEPTION_ACCESS_VIOLATION flags 0x0 at 0x140012345, thread 7", E},
    {"[fex] FATAL: Unhandled signal", E},
    {"[isa] FATAL: the title stopped with exception 0xc0000005, access 8 of 0x0, at 0x0: nothing the engine knows; called from 0x1: x", E},
    {"[isa] FATAL: host SIGILL/SIGTRAP/SIGFPE inside FEX JIT code (FEX internal trap)", E},
    {"[rt] STOP: unimplemented import KERNEL32!CreateFiber called", W},
    {"[isa] host code called exe+0x1234, from x+0x10: the call was made through the translator instead (call 1 of this kind)", W},
    {"[isa] the title called f+0x0 of the host, from exe+0x1234: the call was made for it (call 1 of this kind)", W},
    {"[rt]   terminating", E},
    {"[mvk-error] VK_ERROR_INITIALIZATION_FAILED: Shader library compile failed", E},
    {"[rt] d3d12: vkCreateImage failed (-3): vk format 97 512x512 usage 0x7 flags 0x0", E},
    {"[rt] d3d12: compute pipeline 41fd could not be built (VkResult -3); its dispatches are dropped", E},
    {"[rt] d3d12: no translated compute shader for cs sha256 41fd22", E},
    {"[rt] d3d12: ExecuteCommandLists: list 2 belongs to a different device; refusing batch", E},
    {"[rt] d3d12: device removed (command buffer 88)", E},
    {"[rt] pipeline compile worker: a job threw", E},
    {"[rt] pipeline compile worker failed: std::bad_alloc", E},
    {"[audio_out] device start failed (-10875): consuming on the host clock", E},
    {"SubmitUpdate -> 0x80004005", E},
    {"SubmitUpdateResult -> 80832104", I},  // digits like these could be a size
    {"SubmitUpdateResult -> 80070005", E},
    {"[rt] d3d12_xs: D3D12XboxCreateDevice: proxy creation failed (hr=0x8007000e)", E},
    {"error: cannot open /var/x", E},
    {"chunk 0 failed", E},  // the 0 names the chunk
    {"[rt] vk-counters: PSO calls graphics: 7 ok 3 failed", E},
    {"[rt] stats ok=0 failed=3", E},
    {"FEX synchronous fault signal 11 trap 14 err 0x6 at 0x7000: reported as EXCEPTION_ACCESS_VIOLATION", E},
    {"The file \xE2\x80\x9Cx.zip\xE2\x80\x9D couldn\xE2\x80\x99t be opened because you don\xE2\x80\x99t have permission to view it.", E},

    {"[gov] WARNING memory about to run out (level 3): 11800 MiB; the title may lose its GPU device or be stopped by the OS", E},
    {"[rt] error: not drawn: vs_hair,ps_hair (draw indexed): Metal refused the pipeline: program_source:12:5: error: no 'x'", E},
    {"[rt] error: still not run: cs_light (dispatch): not implemented (120 times)", E},

    // ---- the engine's logger states it
    {"[W shims] unimplemented: vcruntime140.dll!_set_purecall_handler called from a.exe+0x1 (call 1; policy fail: returns 0 (NULL/FALSE), last error 120 ERROR_CALL_NOT_IMPLEMENTED)", W},
    {"[E loader] package: cannot open /x", E},
    {"[I loader] package: /x, 0 DLLs", I},

    // ---- something is missing, ignored, or done another way
    {"[mvk-warn] VK_ERROR_FEATURE_NOT_PRESENT: something is unavailable", W},
    {"[rt] dxgi: unimplemented IDXGIOutput::TakeOwnership", W},
    {"[rt] xgameruntime: XPackageImpl slot 12 not implemented offline (E_NOTIMPL)", W},
    {"[rt] d3d12_xs: slot 62 extra words 0x1 0x2 (ignored)", W},
    {"[rt] d3d12-metal: no swapchain on the window's layer (0x0)", W},
    {"1D texture height must be 1: 4", W},
    {"R9G9B9E5_SHAREDEXP render target unavailable natively, using B10G11R11_UFLOAT; format 67", W},
    {"custom sampler border colours without VK_EXT_custom_border_color; transparent black instead, index 3", W},
    {"=== 12 call(s) reached unimplemented imports; 0 isa traps (SSE4a, CLWB/CLZERO/MONITORX, cpuid)", W},
    {"[rt] d3d12_xs: STRICT CAP: the wait for 0x7000 hit the cap 4 times; it gets the upstream 8 ms timeout from now on", W},
    {"[rt] d3d12: vkMergePipelineCaches for the session snapshot returned -2", W},
    {"[audio_out] master: stream 1 float: written 480 consumed 480 (host clock 480) padding 0, dropped 0, underruns 2 (960 frames)", W},
    {"[rt] d3d12: mesh shader 41fd was translated before the graphics root window; translate the shaders again", W},
    {"[rt] warning: not drawn yet: vs_hair,ps_hair (draw indexed): pipeline compiling", W},

    // ---- ordinary output, whatever words it uses
    {"[gov] memory +0s (stage game state 0): footprint 538 MiB (budget 7509, 7%); layer vk 0 in 0 (evictable 0, failed allocations 0); level 0", I},
    {"[title] loader rests when memory is refused: done", I},
    {"[host] shaders: (none, so nothing is drawn)", I},
    {"sandbox_extension_issue_file failed for : 2 (No such file or directory)", I},
    {"", I},
    {"[rt] d3d12: 1200 translated shaders (900 fspx, 100 fspx_compute, 100 fspx_gfx, 90 bvh, 10 exe) from /x/index.json", I},
    {"[mvk-info] MoltenVK version 1.4.2, supporting Vulkan version 1.4.334.", I},
    {"[audio_out] master: stream 1 float: written 480 consumed 480 (host clock 480) padding 0, dropped 0, underruns 0 (0 frames)", I},
    {"=== 0 call(s) reached unimplemented imports; 0 isa traps (SSE4a, CLWB/CLZERO/MONITORX, cpuid)", I},
    {"result: 18 passed, 0 failed, 0 skipped", I},
    {"[rt] vk-counters: PSO calls graphics: 7 ok 0 failed", I},
    {"stats: monitors 7 waits 7 woken 7 at budget 7 unarmed 7 wait errors 0", I},
    {"[rt] gpu-memory t=30.0s (steady): layer 900 MiB in 12 allocations: x; failed allocations: none; driver budget: used 900", I},
    {"[rt] note: drawn again: vs_hair,ps_hair, after 1.5 s, left out 42 times", I},
    {"errors: 0, warnings: none", I},
    {"finished without errors", I},
    {"finished without an error", I},
    {"no errors, no warnings", I},
    {"the block is not corrupt and nothing was lost", W},
    {"3 textures made and 0 dropped", I},
    {"[rt] d3d12: movie planes: 3 sets copied on the GPU, 0 copies failed", I},
    {"[rt] d3d12-metal: SIGABRT and std::terminate print a backtrace ([d3m-crash]; GTA6RT_METAL_CRASH_BACKTRACE=0 turns it off)", I},
    {"[rt] d3d12: slot-133 shadow copies by cause, KiB a submission: pinned 1.5, read-only (not ours) 1.5, copy-on-write 1.5", I},
    {"[rt] xgameruntime: initialized (offline)", I},
    {"[rt] dxgi: output 1920x1080@60", I},
};

static std::vector<std::string> split(const std::vector<std::string>& pieces, bool flush = true) {
    std::vector<std::string> out;
    LineSplitter s;
    const auto keep = [&](const std::string& l) { out.push_back(l); };
    for (const std::string& p : pieces) s.feed(p, keep);
    if (flush) s.flush(keep);
    return out;
}

static void append(const std::string& path, const std::string& text) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0644);
    CHECK(fd >= 0 && ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size()));
    ::close(fd);
}

int main() {
    // ---- severities
    for (const Case& c : kCases) {
        ++g_checks;
        const LogLevel got = classify_line(c.line);
        if (got != c.level) {
            ++g_failed;
            std::printf("FAILED: %s instead of %s: %s\n", log_level_name(got), log_level_name(c.level), c.line);
        }
    }
    CHECK(classify_line(std::string(100000, 'x') + " failed") == I);  // only the start of a line is read
    CHECK(classify_line(std::string(3000, ' ') + "[") == I);

    // ---- iOS's own log
    CHECK(classify_system("com.apple.launchservices: 59638328 Plugin query method called") == I && classify_system("com.apple.ManagedConfiguration: Reading from public effective user settings.") == I);
    CHECK(classify_system("com.apple.Metal: failed to compile") == W && classify_system("") == W);

    // ---- NSLog's prefix
    CHECK(without_nslog_prefix("2026-12-23 03:01:02.123 PortBeta[88:1234] [portbeta] hello") == "[portbeta] hello");
    CHECK(without_nslog_prefix("2026-12-23 03:01:02.123456+0000 Leonida Dev[88:1a2f] text [x] more") == "text [x] more");
    CHECK(without_nslog_prefix("[rt] d3d12: ready") == "[rt] d3d12: ready");
    CHECK(without_nslog_prefix("2026-12-23 03:01:02.123 no brackets") == "2026-12-23 03:01:02.123 no brackets");
    CHECK(without_nslog_prefix("2026-12-23 03:01:02").size() == 19);
    CHECK(without_nslog_prefix("").empty());

    // ---- lines
    using Lines = std::vector<std::string>;
    CHECK((split({"one\ntwo\r\n\nthr", "ee\nfo", "ur"}) == Lines{"one", "two", "three", "four"}));
    CHECK((split({"done\nhalf"}, false) == Lines{"done"}));
    CHECK((split({"\x1b[31mred\x1b[0m\tx\x07\n"}) == Lines{"red    x"}));
    CHECK((split({"caf\xC3", "\xA9 \xFF\xD8\xA7\xD9\x84 \xE2\x82\n"}) == Lines{"caf\xC3\xA9 ?\xD8\xA7\xD9\x84 ??"}));  // a character cut in two is whole again
    CHECK((split({"\xED\xA0\x80 \xC0\xAF \xF4\x90\x80\x80\n"}) == Lines{"??? ?? ????"}));  // a surrogate, an overlong form, past U+10FFFF
    {
        const Lines l = split({std::string(5000, 'a'), std::string(100, 'b') + "\nnext\n"});
        CHECK(l.size() == 2 && l[0] == std::string(LineSplitter::kMaxLine, 'a') + " ... (3100 more bytes)" && l[1] == "next");
    }

    // ---- the store
    {
        LogStore store(3);
        CHECK(store.newest(I, 10).empty() && store.version() == 0);
        store.add(LogSource::Engine, E, "first error", 1000);
        for (int i = 0; i < 500; ++i) store.add(LogSource::Engine, I, "line " + std::to_string(i), 2000 + i);
        store.add(LogSource::App, W, "careful", 3000);
        store.add(LogSource::App, W, "careful", 4000);
        store.add(LogSource::App, W, "careful", 5000);
        auto all = store.newest(I, 100);
        CHECK(all.size() == 5 && all[0].text == "first error" && all[1].text == "line 497" && all[3].text == "line 499" && all[4].text == "careful");
        CHECK(all[4].repeats == 3 && all[4].time_ms == 5000 && all[0].repeats == 1);
        CHECK(store.newest(I, 2).size() == 2 && store.newest(I, 2)[1].text == "careful" && store.newest(I, 0).empty());
        CHECK(store.newest(W, 100).size() == 2 && store.newest(E, 100).size() == 1);
        const LogSource app = LogSource::App;
        CHECK(store.newest(I, 100, &app).size() == 1);
        const LogStore::Counts c = store.counts();
        CHECK(c.errors == 1 && c.warnings == 3 && c.infos == 500 && store.version() == 504);
        // A repeated line moves to where it was seen last; another line of its kind in between starts a new entry.
        store.add(LogSource::Engine, E, "first error", 6000);
        all = store.newest(I, 100);
        CHECK(all.back().text == "first error" && all.back().repeats == 2 && all.size() == 5);
        store.add(LogSource::Engine, E, "second error", 6000);
        store.add(LogSource::Engine, E, "first error", 6000);
        CHECK(store.newest(E, 100).size() == 3);
        const std::string text = format_entries(store.newest(I, 100));
        CHECK(text.find(" line 497\n") == 8 && text.find(" WARN [app] careful (x3)\n") != std::string::npos);
        CHECK(text.find(" ERROR second error\n") != std::string::npos);
        store.clear();
        CHECK(store.newest(I, 100).empty() && store.counts().errors == 0 && store.version() == 508);
    }
    {
        LogStore store;
        std::vector<std::thread> writers;
        for (int t = 0; t < 4; ++t)
            writers.emplace_back([&, t] {
                for (int i = 0; i < 1000; ++i) store.add(static_cast<LogSource>(t % 3), static_cast<LogLevel>(i % 3), "t" + std::to_string(t) + " " + std::to_string(i), i);
            });
        for (int i = 0; i < 50; ++i) (void)store.newest(I, 100);
        for (auto& w : writers) w.join();
        const auto all = store.newest(I, 10000);
        bool ordered = all.size() == 4000;
        for (size_t i = 1; i < all.size(); ++i) ordered &= all[i - 1].seq < all[i].seq;
        CHECK(ordered);
    }

    // ---- a growing file
    {
        const char* base = std::getenv("TMPDIR");
        std::string dir = std::string(base && *base ? base : "/tmp") + "/log_lines_test_XXXXXX";
        CHECK(mkdtemp(dir.data()) != nullptr);
        const std::string path = dir + "/x.log";
        std::string got;
        FileTail tail(path, false);
        CHECK(!tail.read(100, &got) && got.empty());  // not there yet
        append(path, "abc");
        CHECK(tail.read(100, &got) && got == "abc");
        CHECK(!tail.read(100, &got));
        append(path, "defghi");
        got.clear();
        CHECK(tail.read(4, &got) && got == "defg" && tail.read(4, &got) && got == "defghi" && !tail.read(4, &got));
        // Cut back to nothing and written again.
        CHECK(::truncate(path.c_str(), 0) == 0);
        append(path, "new");
        got.clear();
        CHECK(tail.read(100, &got) && got == "new");
        // Renamed away and made anew; the rest of the old file is read first.
        append(path, " tail");
        CHECK(::rename(path.c_str(), (path + ".1").c_str()) == 0);
        append(path, "second file");
        got.clear();
        CHECK(tail.read(100, &got) && got == " tail");
        CHECK(tail.read(100, &got) && got == " tailsecond file");
        // What an earlier run left is skipped, what comes after is not.
        FileTail later(path, true);
        got.clear();
        CHECK(!later.read(100, &got));
        append(path, "!");
        CHECK(later.read(100, &got) && got == "!");
        ::unlink(path.c_str());
        ::unlink((path + ".1").c_str());
        ::rmdir(dir.c_str());
    }

    CHECK(clock_text(1766458862000).size() == 8 && clock_text(0)[2] == ':');

    {  // the errors of an earlier run, and its report on a crash whole
        LastErrors last;
        for (const char* line : {"[rt] d3d12: ready", "[rt] error: one", "[isa] FATAL: two", "[seh]     #1  0x150001234 (game.exe+0x1234)", "[seh]   rip 0000000000000000"}) last.add(line);
        CHECK((Lines(last.lines().begin(), last.lines().end()) == Lines{"[rt] error: one", "[isa] FATAL: two", "[seh]     #1  0x150001234 (game.exe+0x1234)", "[seh]   rip 0000000000000000"}));
        for (size_t i = 0; i < LastErrors::kReport; ++i) last.add("an ordinary line");
        CHECK(last.lines().size() == 1 + LastErrors::kReport && last.lines().back() == "an ordinary line");
        last.add("an ordinary line");
        last.add("2026-12-23 03:01:02.123 PortBeta[88:1] [portbeta] ERROR three");
        CHECK(last.lines().size() == 2 + LastErrors::kReport);
        for (size_t i = 0; i < LastErrors::kLines; ++i) last.add("error: " + std::to_string(i));
        CHECK(last.lines().size() == LastErrors::kLines && last.lines().front() == "error: 0");
    }
    std::printf("log_lines_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
