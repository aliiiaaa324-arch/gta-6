// Host test of SetupChecks.cpp: the list of the Setup page and the step the Play page offers, for the states a phone goes through from a
// fresh install to a game that may start.
#include "../SetupChecks.h"

#include <cstdio>
#include <string>

using namespace via::app;
using State = Check::State;
using Fix = Check::Fix;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
static constexpr uint64_t kGiB = 1ull << 30;

static Scan game(bool shaders) {
    Scan s;
    s.layout = Layout::XboxPackage;
    s.package_dir = "/games/Example";
    s.executables = {"/games/Example/Example.exe"};
    s.starts = {"Example.exe", "shaders.rpf"};
    s.shaders_rpf_bytes = 1;
    if (shaders) {
        s.shader_dir = "/games/Example/apple/spirv";
        s.shader_native_hashes = s.metal_texts = s.texture_profile = true;
    }
    return s;
}

static OwnShaders listed(int all, int made, int refused = 0) {
    OwnShaders s;
    s.state = OwnShaders::State::Listed;
    s.all = all, s.made = made, s.refused = refused;
    return s;
}

// A target phone with a complete game that brings its shaders, JIT ready and the engine test passed.
static SetupFacts ready() {
    SetupFacts f;
    f.have_game = true;
    f.game = game(true);
    f.jit.engine_linked = true;
    f.jit.txm = Txm::Present;
    f.jit.arena = ArenaState::Ready;
    f.jit.arena_bytes = 512ull << 20;
    f.test = EngineTest::Passed;
    f.test_note = "18 passed, 0 failed";
    f.may_hold_bytes = 16 * kGiB;
    f.free_bytes = 100 * kGiB;
    return f;
}

static State state(const SetupFacts& f, const char* key) {
    const std::vector<Check> all = setup_checks(f);
    const Check* c = find_check(all, key);
    if (!c) {
        ++g_failed;
        std::printf("FAIL: no check %s\n", key);
        return State::Problem;
    }
    return c->state;
}

static void test_a_phone_that_is_ready() {
    const std::vector<Check> all = setup_checks(ready());
    CHECK(count_of(all, State::Fine) == all.size());
    CHECK(next_fix(all) == nullptr);
    const PlayStep s = play_step(all);
    CHECK(s.starts_game && s.headline == "Ready" && s.button == "Play" && s.detail.empty());
    CHECK(find_check(all, "game")->detail == "Found what starts the game: Example.exe and shaders.rpf.");
}

static void test_an_incomplete_copy() {
    SetupFacts f = ready();
    f.game.missing = {"appdata0.rpf"};
    const std::vector<Check> all = setup_checks(f);
    CHECK(state(f, "missing") == State::Problem && find_check(all, "missing")->fix == Fix::AddGame);
    CHECK(has(find_check(all, "missing")->detail, "appdata0.rpf is not in the game's folder"));
    const PlayStep s = play_step(all);
    CHECK(s.starts_game && has(s.detail, "Incomplete copy: appdata0.rpf") && has(s.warning, "appdata0.rpf"));  // said before Play, not forbidden
    CHECK(play_step(setup_checks(ready())).warning.empty());
    f.game.missing = {"shaders.rpf"};  // not even this one
    f.game.shaders_rpf_bytes = 0;
    f.game.shader_native_hashes = f.game.metal_texts = false;
    f.shaders.state = OwnShaders::State::Listing;
    CHECK(play_step(setup_checks(f)).starts_game && has(play_step(setup_checks(f)).warning, "stays black") && state(f, "shaders") == State::Problem);
    CHECK(find_check(setup_checks(ready()), "missing") == nullptr);
    f = ready();
    f.game.missing = {"appdata0.rpf", "msvcp140.dll", "vcruntime140.dll"};
    CHECK(has(play_step(setup_checks(f)).warning, "appdata0.rpf, msvcp140.dll and vcruntime140.dll are not in") && has(play_step(setup_checks(f)).warning, "The .dll files lie beside the .exe."));
    // a shaders.rpf that cannot be used: said before Play too, and another try does not help
    f.game.missing.clear();
    f.game.shader_native_hashes = f.game.metal_texts = false;
    f.shaders.state = OwnShaders::State::Failed;
    f.shaders.error = "shaders.rpf (3.0 MB) has no shader in it: it is damaged, or it is another file.";
    CHECK(find_check(setup_checks(f), "shaders")->fix == Fix::AddGame && has(play_step(setup_checks(f)).warning, "shaders.rpf (3.0 MB) has no shader in it") && play_step(setup_checks(f)).starts_game);
    f.game.missing = {"appdata0.rpf"};
    CHECK(has(play_step(setup_checks(f)).warning, "appdata0.rpf is not in") && has(play_step(setup_checks(f)).warning, "\n\nshaders.rpf (3.0 MB)"));
}

static void test_the_rest_of_the_copy() {
    using Kind = FileFault::Kind;
    SetupFacts f = ready();
    f.files.known = true;
    CHECK(find_check(setup_checks(f), "files") == nullptr && play_step(setup_checks(f)).warning.empty());
    f.files.faults = {{"audio.rpf", Part::Sound, Kind::Missing, 0, 28543454672u, {}}};
    PlayStep s = play_step(setup_checks(f));
    CHECK(s.starts_game && s.light && has(s.warning, "audio.rpf (the sound) is missing.") && has(s.warning, "You can play without it."));
    f.files.faults.insert(f.files.faults.begin(), {"levels.rpf", Part::City, Kind::Short, 12100000000u, 76155065056u, {}});
    s = play_step(setup_checks(f));
    CHECK(s.starts_game && !s.light && has(s.warning, "12.1 GB of 76.2 GB") && has(s.warning, "The game can stop at them.") && has(s.detail, "2 files are not right: "));
    f.files.faults = {{"appdata0.rpf", Part::Start, Kind::Missing, 0, 8880, {}}};  // told once, as what the game stops itself without
    f.game.missing = {"appdata0.rpf"};
    CHECK(find_check(setup_checks(f), "files") == nullptr && find_check(setup_checks(f), "missing") != nullptr);
    f.unpack_unfinished = true;
    f.files.faults[0].file = "audio.rpf";
    CHECK(find_check(setup_checks(f), "files") == nullptr);
}

// The files that start the game are there: nothing about the rest of the copy keeps Play shut.
static void test_the_files_that_start_it_are_enough() {
    for (const auto shaders : {OwnShaders::State::Listed, OwnShaders::State::Failed, OwnShaders::State::CannotMake})
        for (const auto textures : {OwnTextures::State::None, OwnTextures::State::Ready, OwnTextures::State::Failed})
            for (const bool unfinished : {false, true})
                for (const bool missing : {false, true}) {
                    SetupFacts f = ready();
                    f.game = game(false);
                    f.game.shaders_rpf_bytes = 1;
                    if (missing) f.game.missing = {"appdata0.rpf", "data/ttdb/graphics/ttdb_graphics.ttpf"};
                    f.unpack_unfinished = unfinished;
                    f.shaders.state = shaders;
                    f.shaders.error = "the file ends early";
                    f.textures.state = textures;
                    const std::vector<Check> all = setup_checks(f);
                    const PlayStep s = play_step(all);
                    CHECK(s.starts_game && s.button == "Play" && s.fix == Fix::None && find_check(all, "game")->state == State::Fine);
                    CHECK((find_check(all, "unpack") != nullptr) == unfinished && (find_check(all, "missing") != nullptr) == (missing && !unfinished));
                    CHECK(s.detail.empty() == (!missing && !unfinished && shaders == OwnShaders::State::Listed && textures != OwnTextures::State::Failed));
                }
}

static void test_the_way_from_a_fresh_install() {
    SetupFacts f;  // nothing done, on a phone with TXM
    f.jit.engine_linked = true;
    f.jit.txm = Txm::Present;
    f.free_bytes = 100 * kGiB;
    PlayStep s = play_step(setup_checks(f));
    CHECK(s.headline == "Welcome" && s.fix == Fix::AddGame && !s.starts_game && s.button == "Add your game");
    CHECK(find_check(setup_checks(f), "shaders") == nullptr);  // nothing to say about them before there is a game

    f.have_game = true;
    f.game = game(false);
    f.shaders.state = OwnShaders::State::Listing;
    s = play_step(setup_checks(f));  // reading the shaders does not hold up what a button can do
    CHECK(s.headline == "Almost ready" && s.fix == Fix::EnableJit && s.button == "Enable JIT");
    CHECK(find_check(setup_checks(f), "test") == nullptr);  // the engine cannot be tested before it may run

    f.jit.attached = f.jit.debugged = true;
    CHECK(play_step(setup_checks(f)).button == "Prepare JIT");

    f.jit.arena = ArenaState::WaitingForDebugger;
    s = play_step(setup_checks(f));
    CHECK(s.headline == "Almost ready" && s.waits_for == "shaders" && !s.starts_game);
    f.shaders = listed(29277, 12);
    s = play_step(setup_checks(f));
    CHECK(s.headline == "Almost ready" && s.fix == Fix::None && s.waits_for == "jit" && s.button == "Waiting for JIT" && !s.starts_game);

    f.jit.arena = ArenaState::Ready;
    s = play_step(setup_checks(f));
    CHECK(s.starts_game && s.headline == "Ready" && s.waits_for.empty());
}

static void test_the_game() {
    SetupFacts f = ready();
    f.unpack_unfinished = true;
    PlayStep s = play_step(setup_checks(f));
    CHECK(s.starts_game && has(s.detail, "Not all unpacked: ") && !s.warning.empty() && next_fix(setup_checks(f))->fix == Fix::FinishUnpacking);
    f.game.executables.clear();  // the archive has not come to what starts it
    s = play_step(setup_checks(f));
    CHECK(s.headline == "Not ready" && s.fix == Fix::FinishUnpacking && !s.starts_game && s.button == "Continue unpacking" && has(s.detail, "goes on where it stopped"));

    f = ready();
    f.game = Scan{};
    f.game.problems = {"No shaders.rpf in this folder."};
    s = play_step(setup_checks(f));
    CHECK(s.headline == "Not ready" && s.detail == "No shaders.rpf in this folder." && s.fix == Fix::AddGame);
    CHECK(find_check(setup_checks(f), "shaders") == nullptr);
}

static void test_the_shaders_the_app_makes() {
    using Own = OwnShaders::State;
    SetupFacts f = ready();
    f.game = game(false);
    PlayStep s = play_step(setup_checks(f));
    CHECK(s.headline == "Almost ready" && s.fix == Fix::PrepareShaders && s.button == "Prepare shaders" && s.waits_for.empty());
    CHECK(next_fix(setup_checks(f))->fix == Fix::PrepareShaders);

    f.shaders.state = Own::Listing;
    f.shaders.part = 0.43;
    s = play_step(setup_checks(f));
    CHECK(state(f, "shaders") == State::Working && !s.starts_game && s.waits_for == "shaders" && s.button == "Preparing shaders");
    CHECK(has(s.detail, "43%") && next_fix(setup_checks(f)) == nullptr);

    f.shaders.state = Own::Failed;
    f.shaders.error = "No space left on device";
    s = play_step(setup_checks(f));
    CHECK(s.starts_game && has(s.detail, "No space left on device. The game starts without them"));  // the start is not refused, but it says what will be missing
    CHECK(next_fix(setup_checks(f))->fix == Fix::PrepareShaders && next_fix(setup_checks(f))->button == "Try again");

    f.shaders = listed(29277, 1204, 3);  // not all of them are needed to start
    s = play_step(setup_checks(f));
    CHECK(state(f, "shaders") == State::Fine && s.starts_game && s.detail.empty() && find_check(setup_checks(f), "textures") == nullptr);
    CHECK(has(find_check(setup_checks(f), "shaders")->detail, "1,204 of 29,277 are ready.") && has(find_check(setup_checks(f), "shaders")->detail, " 3 cannot"));
    f.shaders = listed(1000, 1000);
    CHECK(find_check(setup_checks(f), "shaders")->detail == "1,000 are ready.");
    f.shaders = listed(999, 990, 9);
    CHECK(has(find_check(setup_checks(f), "shaders")->detail, "990 are ready. 9 cannot"));

    f.shaders = {};
    f.shaders.state = Own::CannotMake;
    f.shaders.error = "Python is missing";
    s = play_step(setup_checks(f));  // the start is not refused, but it says what will be missing
    CHECK(state(f, "shaders") == State::Problem && s.starts_game && has(s.detail, "Shaders") && has(s.detail, "nothing is drawn"));
}

static void test_the_texture_profile_the_app_makes() {
    using Own = OwnTextures::State;
    SetupFacts f = ready();
    f.game = game(false);
    f.shaders = listed(29277, 40);
    f.textures.state = Own::Making;
    f.textures.part = 0.431;
    PlayStep s = play_step(setup_checks(f));  // the engine reads it once, so the game waits for it
    CHECK(s.headline == "Almost ready" && !s.starts_game && s.waits_for == "textures" && s.button == "Preparing textures" && has(s.detail, " 43% done"));
    f.jit.arena = ArenaState::Idle;
    CHECK(play_step(setup_checks(f)).fix == Fix::EnableJit);  // meanwhile there is something for a button

    f = ready();
    f.game.texture_profile = false;  // the game's folder brings the shaders only
    f.textures.state = Own::Ready;
    s = play_step(setup_checks(f));
    CHECK(state(f, "textures") == State::Fine && s.starts_game && s.detail.empty());
    f.textures.state = Own::Failed;
    f.textures.error = "no texture pool can be read";
    s = play_step(setup_checks(f));
    CHECK(s.starts_game && has(s.detail, "Textures: ") && has(s.detail, "no texture pool"));
    CHECK(next_fix(setup_checks(f))->key == "textures" && next_fix(setup_checks(f))->fix == Fix::PrepareShaders);
    f.game.texture_profile = true;
    CHECK(find_check(setup_checks(f), "textures") == nullptr);
}

static void test_the_shaders_a_game_folder_brings() {
    SetupFacts f = ready();
    f.shaders.state = OwnShaders::State::CannotMake;  // nobody asks for the app's own
    CHECK(state(f, "shaders") == State::Fine && play_step(setup_checks(f)).detail.empty());

    f = ready();
    f.game.metal_texts = false;  // only a part of them: the app makes its own
    CHECK(state(f, "shaders") == State::ToDo);
    f.game.metal_texts = true;
    f.game.shader_native_hashes = false;
    CHECK(state(f, "shaders") == State::ToDo);
}

static void test_jit() {
    SetupFacts f = ready();
    f.jit.arena = ArenaState::Failed;
    f.jit.message = "The debugger went away.";
    const std::vector<Check> all = setup_checks(f);
    CHECK(find_check(all, "jit")->state == State::Problem && find_check(all, "jit")->fix == Fix::EnableJit);
    CHECK(has(find_check(all, "jit")->detail, "The debugger went away."));
    CHECK(play_step(all).headline == "Not ready");

    f = ready();
    f.jit.arena = ArenaState::Idle;
    f.jit_note = "StikDebug is not installed.";
    CHECK(find_check(setup_checks(f), "jit")->detail == "StikDebug is not installed." && state(f, "jit") == State::Problem);
    f.jit.arena = ArenaState::WaitingForDebugger;  // the engine waits on, but nobody will attach
    CHECK(state(f, "jit") == State::Problem && play_step(setup_checks(f)).fix == Fix::EnableJit);
    f.jit.arena = ArenaState::Ready;  // what a press said earlier is over once the memory is there
    CHECK(state(f, "jit") == State::Fine);

    f = ready();
    f.jit.arena = ArenaState::Working;
    f.jit_seconds = 5;
    CHECK(state(f, "jit") == State::Working && !has(find_check(setup_checks(f), "jit")->detail, "universal.js"));
    f.jit_seconds = 90;
    CHECK(state(f, "jit") == State::Working && has(find_check(setup_checks(f), "jit")->detail, "universal.js"));
}

static void test_a_build_without_the_engine() {
    SetupFacts f = ready();
    f.jit = JitFacts{};
    const std::vector<Check> all = setup_checks(f);
    CHECK(find_check(all, "engine")->state == State::Problem && find_check(all, "jit") == nullptr && find_check(all, "test") == nullptr);
    const PlayStep s = play_step(all);
    CHECK(!s.starts_game && s.fix == Fix::None && s.headline == "Not ready" && has(s.detail, "no engine"));
}

static void test_the_engine_test() {
    SetupFacts f = ready();
    f.test = EngineTest::NotRun;
    CHECK(state(f, "test") == State::Advice);
    CHECK(next_fix(setup_checks(f))->fix == Fix::TestEngine);
    CHECK(play_step(setup_checks(f)).starts_game);
    f.test = EngineTest::Running;
    CHECK(state(f, "test") == State::Working && next_fix(setup_checks(f)) == nullptr);
    f.test = EngineTest::Failed;
    f.test_note = "2 cases failed";
    CHECK(state(f, "test") == State::Problem && find_check(setup_checks(f), "test")->detail == "2 cases failed");
    f.test = EngineTest::EndedTheApp;
    f.test_note = "guest code";
    CHECK(has(find_check(setup_checks(f), "test")->detail, "guest code"));
}

static void test_the_phone() {
    SetupFacts f = ready();
    f.may_hold_bytes = 11 * kGiB;
    CHECK(state(f, "memory") == State::Advice && has(find_check(setup_checks(f), "memory")->detail, "11.0 GiB"));
    CHECK(has(find_check(setup_checks(f), "memory")->detail, "lies in a file"));
    f.free_bytes = kMemoryFileRoom - 1;
    CHECK(!has(find_check(setup_checks(f), "memory")->detail, "lies in a file"));
    CHECK(state(f, "storage") == State::Advice && has(find_check(setup_checks(f), "storage")->detail, "With 11 GiB free"));
    f.free_bytes = kMemoryFileRoom;
    CHECK(state(f, "storage") == State::Fine);
    f.may_hold_bytes = 3 * kGiB;
    CHECK(state(f, "memory") == State::Problem);
    f.may_hold_bytes = 0;  // the Simulator does not say
    CHECK(find_check(setup_checks(f), "memory") == nullptr);

    f = ready();
    f.free_bytes = kLowFreeBytes - 1;
    CHECK(state(f, "storage") == State::Advice && has(find_check(setup_checks(f), "storage")->detail, "make some room"));
    f.low_power = true;
    f.heat = 2;
    CHECK(state(f, "battery") == State::Advice && state(f, "heat") == State::Advice);
    CHECK(play_step(setup_checks(f)).starts_game);

    f = ready();
    f.signing = {{"a", "get-task-allow: yes", Level::Ok, "Good."}, {"b", "increased-memory-limit: no", Level::Warn, "Far below."}};
    CHECK(state(f, "signing") == State::Problem && has(find_check(setup_checks(f), "signing")->detail, "increased-memory-limit: no. Far below."));
    f.signing.pop_back();
    CHECK(state(f, "signing") == State::Fine);
    f.signing = {{"a", "get-task-allow: not readable", Level::Info, ""}};
    CHECK(find_check(setup_checks(f), "signing") == nullptr);
}

static void test_what_the_game_needs_comes_before_advice() {
    SetupFacts f = ready();
    f.test = EngineTest::NotRun;
    f.have_game = false;
    CHECK(next_fix(setup_checks(f))->fix == Fix::AddGame);
    f = ready();
    f.jit.arena = ArenaState::Idle;
    f.have_game = false;
    CHECK(next_fix(setup_checks(f))->fix == Fix::AddGame);
    f.have_game = true;
    CHECK(next_fix(setup_checks(f))->fix == Fix::EnableJit);
}

int main() {
    test_a_phone_that_is_ready();
    test_the_rest_of_the_copy();
    test_an_incomplete_copy();
    test_the_files_that_start_it_are_enough();
    test_the_way_from_a_fresh_install();
    test_the_game();
    test_the_shaders_the_app_makes();
    test_the_texture_profile_the_app_makes();
    test_the_shaders_a_game_folder_brings();
    test_jit();
    test_a_build_without_the_engine();
    test_the_engine_test();
    test_the_phone();
    test_what_the_game_needs_comes_before_advice();
    std::printf("setup_checks_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
