#include "SetupChecks.h"

#include <algorithm>
#include <cstdio>

#include "TargetPhones.h"

namespace via::app {

namespace {

using State = Check::State;
using Fix = Check::Fix;

std::string gib(uint64_t bytes) {
    char b[32];
    std::snprintf(b, sizeof b, "%.1f GiB", static_cast<double>(bytes) / static_cast<double>(1ull << 30));
    return b;
}

std::string file_name(const std::string& path) { return path.substr(path.find_last_of('/') + 1); }

Check game_check(const SetupFacts& f) {
    Check c{"game", "Game files", "", State::Fine, true, Fix::None, ""};
    if (!f.have_game) {
        c.state = State::ToDo;
        c.detail = "Add the folder of your own copy, the one with shaders.rpf in it, or a ZIP or RAR of it.";
        c.fix = Fix::AddGame;
        c.button = "Add your game";
    } else if (f.unpack_unfinished) {
        c.state = State::Problem;
        c.detail = "The last unpack into this game did not finish. Import the same archive again and it goes on where it stopped.";
        c.fix = Fix::FinishUnpacking;
        c.button = "Continue unpacking";
    } else if (!f.game.ready()) {
        c.state = State::Problem;
        c.detail = f.game.problems.empty() ? "The engine finds no game in this folder." : f.game.problems.front();
        c.fix = Fix::AddGame;
        c.button = "Choose the game again";
    } else {
        c.detail = file_name(f.game.executables.front()) + ", shaders.rpf " + gib(f.game.shaders_rpf_bytes);
    }
    return c;
}

// The engine cannot give the title's own shaders to the phone's GPU: it reads the Metal texts made of them.
Check shader_check(const Scan& game) {
    Check c{"shaders", "Shaders", "", State::Fine, false, Fix::None, ""};
    if (game.shader_dir.empty()) {
        c.state = State::ToDo;
        c.detail = "Not prepared. Make them once on a computer from your game files with tools/ios/build_shader_corpus.py and copy the apple folder it "
                   "writes into the game folder. Without them the game starts, but nothing is drawn.";
    } else if (!game.metal_texts) {
        c.state = State::Problem;
        c.detail = "The Metal part is missing (apple/metal), and the engine does not draw the game's world without it. Run tools/ios/build_shader_corpus.py "
                   "again and copy the whole apple folder.";
    } else if (!game.shader_native_hashes) {
        c.state = State::Problem;
        c.detail = "native_hashes.txt is missing beside index.json, so many pipelines cannot be built. The shader tool writes it: copy the whole apple folder.";
    } else {
        c.detail = "Found. The phone's GPU compiles each one the first time the game uses it, so a first run is slow.";
    }
    return c;
}

// StikDebug's universal.js prepares the pages in seconds; its older script does not know this app's break instruction and never lets the
// app go on.
constexpr double kSlowJitSeconds = 60;

Check jit_check(const SetupFacts& f) {
    const JitAdvice a = advise(f.jit);
    Check c{"jit", "JIT", a.headline + ". " + a.detail, State::Fine, true, Fix::None, ""};
    switch (a.health) {
        case JitHealth::Ready: c.detail = a.headline; return c;
        case JitHealth::Waiting:
            c.state = State::Working;
            if (f.jit.arena == ArenaState::Working && f.jit_seconds > kSlowJitSeconds)
                c.detail = "The debugger is taking very long, so StikDebug is probably running another script. Close this app, open it again and let StikDebug use universal.js.";
            if (f.jit_note.empty()) return c;
            break;
        case JitHealth::Failed: c.state = State::Problem; break;
        case JitHealth::Needs:
        case JitHealth::Unavailable: c.state = State::ToDo; break;
    }
    if (!f.jit_note.empty()) {
        c.state = State::Problem;
        c.detail = f.jit_note;
    }
    c.fix = Fix::EnableJit;
    c.button = f.jit.attached && a.can_prepare ? "Prepare JIT" : "Enable JIT";
    return c;
}

Check memory_check(uint64_t may_hold) {
    Check c{"memory", "Memory", "This app may hold about " + gib(may_hold), State::Fine, false, Fix::None, ""};
    const std::vector<MemoryPhase>& phases = memory_phases();
    const std::string on_a_mac = " held " + gib(phases.back().need_low) + " to " + gib(phases.back().need_high) + " on a Mac";
    switch (overall_fit(evaluate_memory_fit(may_hold))) {
        case Fit::Fits: c.detail += ", more than the game held anywhere on a Mac."; break;
        case Fit::Tight:
            c.state = State::Advice;
            c.detail += ". That is enough for the menus; the open world" + on_a_mac + ", so iOS may close the app there.";
            break;
        case Fit::TooSmall:
        case Fit::Unknown:
            c.state = State::Problem;
            c.detail += ". The menus alone held " + gib(phases.front().need_low) + " on a Mac.";
            break;
    }
    return c;
}

}  // namespace

std::vector<Check> setup_checks(const SetupFacts& f) {
    std::vector<Check> out;
    if (!f.jit.engine_linked)
        out.push_back({"engine", "Engine", "This build of the app has no engine in it, so it cannot start a game.", State::Problem, true, Fix::None, ""});
    out.push_back(game_check(f));
    if (out.back().state == State::Fine) {
        out.push_back(shader_check(f.game));
        if (!f.game.shader_dir.empty() && !f.game.texture_profile)
            out.push_back({"textures", "Texture profile", "apple/bcpack/history.bcph is missing, so many textures cannot be unpacked. The shader tool writes it (step textures).",
                           State::Problem, false, Fix::None, ""});
    }
    if (f.jit.engine_linked) {
        out.push_back(jit_check(f));
        if (out.back().state == State::Fine) {
            Check t{"test", "Engine test", f.test_note, State::Fine, false, Fix::TestEngine, "Run the test"};
            switch (f.test) {
                case EngineTest::NotRun:
                    t.state = State::Advice;
                    t.detail = "Runs a little x86-64 code through the engine on this phone, so that a fault shows before the game starts.";
                    break;
                case EngineTest::Running:
                    t.state = State::Working;
                    t.detail = "Running. This takes a few seconds.";
                    t.fix = Fix::None;
                    break;
                case EngineTest::Passed: t.fix = Fix::None; break;
                case EngineTest::Failed: t.state = State::Problem; break;
                case EngineTest::EndedTheApp:
                    t.state = State::Problem;
                    t.detail = "The last test ended the app in this step: " + f.test_note;
                    break;
            }
            out.push_back(std::move(t));
        }
    }
    if (f.may_hold_bytes) out.push_back(memory_check(f.may_hold_bytes));
    const auto refused = std::find_if(f.signing.begin(), f.signing.end(), [](const SigningRow& r) { return r.level == Level::Warn; });
    if (refused != f.signing.end())
        out.push_back({"signing", "Signing", refused->title + ". " + refused->detail, State::Problem, false, Fix::None, ""});
    else if (std::any_of(f.signing.begin(), f.signing.end(), [](const SigningRow& r) { return r.level == Level::Ok; }))
        out.push_back({"signing", "Signing", "This install may use JIT and the raised memory limits.", State::Fine, false, Fix::None, ""});
    const bool low = f.free_bytes < kLowFreeBytes;
    out.push_back({"storage", "Storage", gib(f.free_bytes) + " free." + (low ? " A run writes its caches, the saves and the log into the app: make some room first." : ""),
                   low ? State::Advice : State::Fine, false, Fix::None, ""});
    if (f.low_power)
        out.push_back({"battery", "Low Power Mode", "It is on, and iOS slows the processor and the GPU down. Turn it off in Control Centre or in Settings, Battery.", State::Advice, false,
                       Fix::None, ""});
    if (f.heat >= 2) out.push_back({"heat", "Heat", "The phone is hot, and iOS slows it down. Let it cool before you play.", State::Advice, false, Fix::None, ""});
    return out;
}

const Check* find_check(const std::vector<Check>& checks, const std::string& key) {
    const auto it = std::find_if(checks.begin(), checks.end(), [&](const Check& c) { return c.key == key; });
    return it == checks.end() ? nullptr : &*it;
}

const Check* next_fix(const std::vector<Check>& checks) {
    for (const bool needed : {true, false})
        for (const Check& c : checks)
            if (c.needed == needed && c.fix != Fix::None && c.state != State::Fine) return &c;
    return nullptr;
}

size_t count_of(const std::vector<Check>& checks, State state) {
    return static_cast<size_t>(std::count_if(checks.begin(), checks.end(), [&](const Check& c) { return c.state == state; }));
}

PlayStep play_step(const std::vector<Check>& checks) {
    for (const Check& c : checks) {
        if (!c.needed || c.state == State::Fine) continue;
        PlayStep s{"Not ready", c.detail, c.button, false, c.fix};
        if (c.key == "game" && c.state == State::ToDo) s.headline = "Welcome";
        else if (c.key == "jit" && c.state != State::Problem) s.headline = "Almost ready";
        if (c.state == State::Working) s.button = "Waiting for " + c.title;
        else if (c.fix == Fix::None) s.button = "Play";
        return s;
    }
    PlayStep s{"Ready", "", "Play", true, Fix::None};
    for (const char* key : {"shaders", "textures"})
        if (const Check* c = find_check(checks, key); c && c->state != State::Fine) {
            s.detail = c->title + ": " + c->detail;
            break;
        }
    return s;
}

}  // namespace via::app
