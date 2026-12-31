// Host test of GameParts.cpp, on files that have only the names and sizes of a copy (they are sparse) and bytes of this test's own.
#include "../GameParts.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>

using namespace via::app;
namespace fs = std::filesystem;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct Row { const char* path; uint64_t bytes; Part part; };
static const Row kRows[] = {
#include "../GameParts.inc"
};

static void make(const fs::path& p, uint64_t bytes, bool filled = true) {
    fs::create_directories(p.parent_path());
    { std::ofstream f(p, std::ios::binary); }
    fs::resize_file(p, bytes);
    if (!filled || bytes < 12 * 4096 * 4) return;
    std::fstream f(p, std::ios::binary | std::ios::in | std::ios::out);
    for (uint64_t i = 0; i < 12; ++i) {
        f.seekp(static_cast<std::streamoff>(bytes / 12 * i));
        f << "made by the test";
    }
}

int main() {
    char name[] = "/tmp/game_parts_XXXXXX";
    const fs::path top = mkdtemp(name), game = top / "Game";
    const std::string exe = (game / "game_scarlett_master.exe").string();
    make(exe, 120181760);
    for (const Row& r : kRows) make(game / r.path, r.bytes);
    using Kind = FileFault::Kind;
    const auto check = [&](bool inside = true) { return check_files(game.string(), exe, inside); };

    CHECK(check().whole() && check().files == static_cast<int>(std::size(kRows)) && check().inside);

    // What the person hears of each kind of fault.
    fs::remove(game / "audio.rpf");
    make(game / "levels.rpf", 12100000000);
    make(game / "movies.rpf", 8832481776, false);
    make(game / "appdata0.rpf", 0);
    FileReport r = check();
    CHECK(r.faults.size() == 4 && !r.whole());
    CHECK(r.faults[0].file == "appdata0.rpf" && r.faults[0].kind == Kind::Empty);
    CHECK(fault_text(r.faults[0]) == "appdata0.rpf (what the game starts with) is empty");
    CHECK(fault_text(r.faults[1]) == "levels.rpf (the city) is not whole: 12.1 GB of 76.2 GB");
    CHECK(fault_text(r.faults[2]) == "audio.rpf (the sound) is missing");
    CHECK(fault_text(r.faults[3]) == "movies.rpf (the films) is empty inside: its copy or download was not finished");
    CHECK(check(false).faults.size() == 3);  // the last one takes a look inside
    CHECK(faults_text(r, 3) == fault_text(r.faults[0]) + ".\n" + fault_text(r.faults[1]) + ".\nAnd 2 more files.");
    CHECK(check_files(game.string(), exe, true, [] { return true; }).faults.empty());

    CHECK(!r.only_sound_or_films());
    r.faults.erase(r.faults.begin(), r.faults.begin() + 2);
    CHECK(r.only_sound_or_films() && !FileReport{}.only_sound_or_films());

    // Files that lie loose, or with a download's number, go to their places. A name the game has more than once is told by its size.
    make(game / "levels.rpf", 76155065056);
    make(game / "movies.rpf", 8832481776);
    make(game / "appdata0.rpf", 8880);
    fs::remove(game / "appdata0.rpf");
    make(top / "appdata0.rpf", 8880);
    make(top / "stuff/audio(2).rpf", 28543454672);
    fs::rename(game / "data/ttdb/graphics/ttdb_graphics.ttpf", game / "ttdb_graphics.ttpf");
    fs::rename(game / "pack/core_restofworld001/data/ttdb/ui/ttdb_ui.ttpf", game / "ttdb_ui.ttpf");
    r = check();
    CHECK(r.faults.size() == 4);
    for (const FileFault& f : r.faults)
        if (f.kind == Kind::Elsewhere && f.file.find("graphics") != f.file.npos) CHECK(fault_text(f) == "ttdb_graphics.ttpf (what the game starts with) belongs in the folder data/ttdb/graphics");
    const auto done = put_in_place(top.string(), game.string(), exe);
    CHECK(done.size() == 4 && check().whole() && !fs::exists(top / "stuff/audio(2).rpf"));
    CHECK(put_in_place(top.string(), game.string(), exe).empty());

    // Two of one name with wrong sizes are left alone, and so is a whole file in its place.
    fs::remove(game / "data/ttdb/ui/ttdb_ui.ttpf");
    make(game / "ttdb_ui.ttpf", 1000);
    CHECK(put_in_place(game.string(), game.string(), exe).empty() && check().faults.size() == 1 && check().faults[0].kind == Kind::Missing);

    // Another release: nothing is known.
    make(exe, 5000);
    CHECK(!check().known && check().faults.empty() && put_in_place(game.string(), game.string(), exe).empty());

    fs::remove_all(top);
    std::printf("game_parts_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
