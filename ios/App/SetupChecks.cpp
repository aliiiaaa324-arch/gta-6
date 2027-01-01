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

bool has_text(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// "a, b and c"
std::string list_of(const std::vector<std::string>& names) {
    std::string out;
    for (size_t i = 0; i < names.size(); ++i) out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    return out;
}

// A file gets its name only once it is unpacked in full, so the ones that start the game are whole when they are there.
Check unpack_check(bool needed) {
    return {needed ? "game" : "unpack", needed ? "Game files" : "Not all unpacked", std::string("The last unpack into this game did not finish. ") +
            (needed ? "" : "You can play with what is there. ") + "Import the same archive again and it goes on where it stopped.",
            State::Problem, needed, Fix::FinishUnpacking, "Continue unpacking"};
}

Check game_check(const SetupFacts& f) {
    Check c{"game", "Game files", "", State::Fine, true, Fix::None, ""};
    if (!f.have_game) {
        c.state = State::ToDo;
        c.detail = "Add the files of your own copy: its folder, a ZIP or RAR, or the files themselves. The app finds out the rest.";
        c.fix = Fix::AddGame;
        c.button = "Add your game";
    } else if (f.game.ready()) {
        c.detail = "Found what starts the game: " + list_of(f.game.starts) + ".";
    } else if (f.unpack_unfinished) {
        c = unpack_check(true);
    } else {
        c.state = State::Problem;
        c.detail = f.game.problems.empty() ? "The engine finds no game in this folder." : f.game.problems.front();
        c.fix = Fix::AddGame;
        c.button = "Add the game's files";
    }
    return c;
}

// The game starts without these and stops itself soon after (RunLog.cpp has the places).
Check missing_check(const Scan& game) {
    const bool dark = !game.shaders_rpf_bytes && game.missing.front() == "shaders.rpf";
    const bool libraries = game.missing.back().ends_with(".dll");
    return {"missing", "Incomplete copy", list_of(game.missing) + (game.missing.size() > 1 ? " are" : " is") + " not in the game's folder. " +
            (dark ? "Without shaders.rpf nothing can be drawn, so the screen stays black. " : std::string("The game stops itself without ") + (game.missing.size() > 1 ? "them. " : "it. ")) +
            (libraries ? "The .dll files lie beside the .exe. " : "") + "Add what is missing from your own copy.", State::Problem, false, Fix::AddGame, "Add game files"};
}

// The rest of the copy, looked at file by file.
bool files_check(const SetupFacts& f, Check* out) {
    FileReport r = f.files;
    std::erase_if(r.faults, [&](const FileFault& x) { return x.kind == FileFault::Kind::Missing && std::find(f.game.missing.begin(), f.game.missing.end(), x.file) != f.game.missing.end(); });
    if (r.faults.empty()) return false;
    *out = {"files", r.faults.size() == 1 ? "A file is not right" : std::to_string(r.faults.size()) + " files are not right", faults_text(r) +
            (r.only_sound_or_films() ? "\nYou can play without " : "\nThe game can stop at ") + (r.faults.size() == 1 ? "it." : "them.") + " Add from your own copy what is wrong.",
            State::Problem, false, Fix::AddGame, "Add"};
    return true;
}

// The game's shaders are machine code for the console's GPU. The engine gives this phone's GPU the Metal texts made of them: those the
// game's folder brings along, or else the app's own.
constexpr const char* kWithoutShaders = "The game starts without them, but nothing is drawn.";
constexpr const char* kShadersFile = "shaders.rpf ";  // an error of the maker that begins with it is about the file (maker.py, Unfit)

Check shader_check(const Scan& game, const OwnShaders& own) {
    Check c{"shaders", "Shaders", "", State::Fine, false, Fix::None, ""};
    if (game.brings_shaders()) {
        c.detail = "Found in the game's folder. The phone's GPU compiles each one the first time the game uses it, so a first run is slow.";
        return c;
    }
    switch (own.state) {
        case OwnShaders::State::CannotMake:
            c.state = State::Problem;
            c.detail = "This install of the app cannot prepare them: " + own.error + ". " + kWithoutShaders;
            break;
        case OwnShaders::State::NotListed:
            c.state = State::ToDo;
            c.detail = "The app makes them from the game's files for this phone. There is nothing to add.";
            break;
        case OwnShaders::State::Listing:
            c.state = State::Working;
            c.detail = "The app reads them from the game's files by itself, " + std::to_string(static_cast<int>(own.part * 100)) + "% done.";
            c.button = "Preparing shaders";
            break;
        case OwnShaders::State::Failed:
            c.state = State::Problem;
            if (own.error.starts_with(kShadersFile)) {
                c.detail = own.error + " Put the right one in from your own copy. " + kWithoutShaders;
                c.fix = Fix::AddGame;
                c.button = "Add it again";
            } else {
                c.detail = "They cannot be read from the game's files: " + own.error + ". " + kWithoutShaders;
                c.fix = Fix::PrepareShaders;
                c.button = "Try again";
            }
            break;
        case OwnShaders::State::Listed: {
            const std::string refused = own.refused ? " " + count_text(own.refused) + " cannot be translated, and what uses them is not drawn." : "";
            c.detail = own.made + own.refused >= own.all
                ? count_text(own.made) + " are ready." + refused
                : count_text(own.made) + " of " + count_text(own.all) + " are ready. You can play: the app makes the ones the game asks for first." + refused;
            break;
        }
    }
    c.needed = c.state != State::Problem;
    if (c.state == State::ToDo) {
        c.fix = Fix::PrepareShaders;
        c.button = "Prepare shaders";
    }
    return c;
}

Check texture_check(const OwnTextures& own) {
    Check c{"textures", "Textures", "The app can unpack them.", State::Fine, false, Fix::None, ""};
    if (own.state == OwnTextures::State::Making) {
        c.state = State::Working;
        c.needed = true;  // the engine reads the profile only once
        c.detail = "Finding out how the game's textures are packed, " + std::to_string(static_cast<int>(own.part * 100)) + "% done. This is done once.";
        c.button = "Preparing textures";
    } else if (own.state == OwnTextures::State::Failed) {
        c.state = State::Problem;
        c.detail = "Many of them cannot be unpacked: " + own.error;
        c.fix = Fix::PrepareShaders;
        c.button = "Try again";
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
            c.button = "Waiting for JIT";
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

// `file`: there is room for the title's memory in a file.
Check memory_check(uint64_t may_hold, bool file) {
    Check c{"memory", "Memory", "This app may hold about " + gib(may_hold), State::Fine, false, Fix::None, ""};
    const std::vector<MemoryPhase>& phases = memory_phases();
    const std::string on_a_mac = " held " + gib(phases.back().need_low) + " to " + gib(phases.back().need_high) + " on a Mac";
    switch (overall_fit(evaluate_memory_fit(may_hold))) {
        case Fit::Fits: c.detail += ", more than the game held anywhere on a Mac."; break;
        case Fit::Tight:
            c.state = State::Advice;
            c.detail += ". That is enough for the menus; the open world" + on_a_mac + ", so iOS may close the app there.";
            if (file)
                c.detail += " About " + gib(kTitleMemoryInWorld) + " of that was the game's own memory. Here it lies in a file, which iOS should not count; no phone has been measured yet.";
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
        if (f.unpack_unfinished) out.push_back(unpack_check(false));
        else {
            if (!f.game.missing.empty()) out.push_back(missing_check(f.game));
            if (Check c; files_check(f, &c)) out.push_back(std::move(c));
        }
        if (f.game.shaders_rpf_bytes || f.game.brings_shaders()) out.push_back(shader_check(f.game, f.shaders));
        else out.push_back({"shaders", "Shaders", "They come with the game's files, once those are all there.", State::Problem, false, Fix::AddGame, "Add game files"});
        if (!f.game.texture_profile && f.textures.state != OwnTextures::State::None) out.push_back(texture_check(f.textures));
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
    if (f.may_hold_bytes) out.push_back(memory_check(f.may_hold_bytes, f.free_bytes >= kMemoryFileRoom));
    const auto refused = std::find_if(f.signing.begin(), f.signing.end(), [](const SigningRow& r) { return r.level == Level::Warn; });
    if (refused != f.signing.end())
        out.push_back({"signing", "Signing", refused->title + ". " + refused->detail, State::Problem, false, Fix::None, ""});
    else if (std::any_of(f.signing.begin(), f.signing.end(), [](const SigningRow& r) { return r.level == Level::Ok; }))
        out.push_back({"signing", "Signing", "This install may use JIT and the raised memory limits.", State::Fine, false, Fix::None, ""});
    const char* const room = f.free_bytes < kLowFreeBytes ? " A run writes its caches, the saves and the log into the app: make some room first."
        : f.free_bytes < kMemoryFileRoom                  ? " With 11 GiB free the game's memory lies in a file while you play, and iOS is less likely to close the app."
                                                          : "";
    out.push_back({"storage", "Storage", gib(f.free_bytes) + " free." + room, *room ? State::Advice : State::Fine, false, Fix::None, ""});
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

std::string count_text(int n) {
    std::string s = std::to_string(n);
    for (size_t at = s.size(); at > 3; at -= 3) s.insert(at - 3, ",");
    return s;
}

size_t count_of(const std::vector<Check>& checks, State state) {
    return static_cast<size_t>(std::count_if(checks.begin(), checks.end(), [&](const Check& c) { return c.state == state; }));
}

PlayStep play_step(const std::vector<Check>& checks) {
    // The first thing for a button; while there is one, nothing that only takes time holds it up.
    const Check* open = nullptr;
    for (const Check& c : checks) {
        if (!c.needed || c.state == State::Fine) continue;
        if (!open || (open->state == State::Working && c.state != State::Working)) open = &c;
    }
    if (open) {
        PlayStep s{"Not ready", open->detail, open->button, false, open->fix, "", ""};
        if (open->key == "game" && open->state == State::ToDo) s.headline = "Welcome";
        else if (open->key != "game" && open->state != State::Problem) s.headline = "Almost ready";
        if (open->state == State::Working) s.waits_for = open->key;
        else if (open->fix == Fix::None) s.button = "Play";
        return s;
    }
    PlayStep s{"Ready", "", "Play", true, Fix::None, "", ""};
    for (const char* key : {"unpack", "missing", "files"})
        if (const Check* c = find_check(checks, key)) s.warning += (s.warning.empty() ? "" : "\n\n") + c->detail;
    s.light = !find_check(checks, "unpack") && !find_check(checks, "missing") && has_text(s.warning, "You can play without");
    if (const Check* c = find_check(checks, "shaders"); c && c->state == State::Problem && c->detail.starts_with(kShadersFile))
        s.warning += (s.warning.empty() ? "" : "\n\n") + c->detail, s.light = false;
    for (const char* key : {"unpack", "missing", "files", "shaders", "textures"})
        if (const Check* c = find_check(checks, key); c && c->state == State::Problem) {
            s.detail = c->title + ": " + c->detail;
            break;
        }
    return s;
}

}  // namespace via::app
