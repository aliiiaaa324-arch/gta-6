// Host test of AddFiles.cpp with small made-up files: one file after the other comes into the game, and nothing that was picked is changed.
#include "../AddFiles.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "../GameFolder.h"

namespace fs = std::filesystem;
using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
static std::string read(const fs::path& p) {
    std::ostringstream s;
    s << std::ifstream(p, std::ios::binary).rdbuf();
    return s.str();
}
static int parts(const fs::path& dir) {
    int n = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir)) n += e.path().extension() == ".via-part";
    return n;
}
// By the listing: some file systems find a name in any letter case.
static bool holds(const fs::path& dir, const std::string& name) {
    for (const auto& e : fs::directory_iterator(dir))
        if (e.path().filename() == name) return true;
    return false;
}

int main() {
    const fs::path root = fs::temp_directory_path() / "via_add_files_test", game = root / "Games" / "Game", from = root / "picked";
    fs::remove_all(root);
    fs::create_directories(game);

    // file 1, and at another time file 2
    put(from / "Title.exe", "program");
    Added a = add_files({(from / "Title.exe").string()}, game.string());
    CHECK(a.ok() && a.files == 1 && a.bytes == 7 && a.places == std::vector<std::string>{"Title.exe"} && read(game / "Title.exe") == "program");
    CHECK(!scan_game_folder(game.string(), 4).ready());
    put(from / "common.rpf", "one");
    CHECK(add_files({(from / "common.rpf").string()}, game.string()).ok());
    Scan s = scan_game_folder(game.string(), 4);
    CHECK(s.ready() && s.missing == std::vector<std::string>{"shaders.rpf"});  // it can be started, with a warning
    put(from / "SHADERS.rpf", std::string(9u << 20, 's'));  // more than one piece
    std::uint64_t last = 0;
    a = add_files({(from / "SHADERS.rpf").string()}, game.string(), [&](std::uint64_t done, std::uint64_t all, const std::string& name) {
        CHECK(done >= last && done <= all && all == 9u << 20 && name == "SHADERS.rpf");
        last = done;
        return true;
    });
    const bool pieces = last > 0;  // Apple's file system shares the blocks instead
    CHECK(a.ok() && (!pieces || last == 9u << 20) && fs::file_size(game / "SHADERS.rpf") == 9u << 20);
    s = scan_game_folder(game.string(), 4);
    CHECK(s.ready() && s.missing.empty());

    // again, with another letter case: the new one takes the old one's place
    put(from / "b" / "shaders.rpf", "new");
    CHECK(add_files({(from / "b" / "shaders.rpf").string()}, game.string()).ok());
    CHECK(read(game / "SHADERS.rpf") == "new" && !holds(game, "shaders.rpf"));

    // a folder goes into the one of the same name; the file with a place of its own gets there by itself
    put(game / "Data" / "old.rpf", "old");
    put(from / "data" / "audio" / "x.rpf", "x");
    put(from / "data" / ".DS_Store", "no");
    put(from / "ttdb_graphics.ttpf", "t");
    a = add_files({(from / "data").string(), (from / "ttdb_graphics.ttpf").string()}, game.string());
    CHECK(a.ok() && a.files == 2 && read(game / "Data" / "audio" / "x.rpf") == "x" && read(game / "Data" / "old.rpf") == "old");
    CHECK(read(game / "Data" / "ttdb" / "graphics" / "ttdb_graphics.ttpf") == "t" && !holds(game, "data"));

    // a second download of a file takes the first one's place; what lies in a folder keeps its name
    put(from / "shaders(2).rpf", "second");
    put(from / "ttdb_graphics 2.ttpf", "u");
    put(from / "more" / "x(1).rpf", "x");
    a = add_files({(from / "shaders(2).rpf").string(), (from / "ttdb_graphics 2.ttpf").string(), (from / "more").string()}, game.string());
    CHECK(a.ok() && read(game / "SHADERS.rpf") == "second" && read(game / "Data" / "ttdb" / "graphics" / "ttdb_graphics.ttpf") == "u" && read(game / "more" / "x(1).rpf") == "x");
    CHECK(add_files({(from / "b" / "shaders.rpf").string()}, game.string()).ok());

    // stopped half way: the file that was there stays whole, and no piece is left
    int calls = 0;
    a = add_files({(from / "SHADERS.rpf").string()}, game.string(), [&](std::uint64_t, std::uint64_t, const std::string&) { return pieces && ++calls < 3; });
    CHECK(a.cancelled && !a.ok() && read(game / "SHADERS.rpf") == "new" && parts(game) == 0);
    CHECK(read(from / "Title.exe") == "program" && fs::file_size(from / "SHADERS.rpf") == 9u << 20);

    CHECK(!add_files({(root / "nothing").string()}, game.string()).error.empty());
    CHECK(!add_files({(root / "Games").string()}, game.string()).error.empty());  // the game into itself
    fs::create_directories(from / "empty");
    CHECK(!add_files({(from / "empty").string()}, game.string()).error.empty());
    CHECK(add_files({(game / "Title.exe").string()}, game.string()).ok() && read(game / "Title.exe") == "program");  // picked out of the game
    put(from / "c" / "Data", "a file");
    CHECK(!add_files({(from / "c" / "Data").string()}, game.string()).error.empty() && read(game / "Data" / "old.rpf") == "old");

    CHECK(is_archive_name("/a/Game.ZIP") && is_archive_name("g.part1.rar") && is_archive_name("g.r00") && is_archive_name("g.7z"));
    CHECK(!is_archive_name("shaders.rpf") && !is_archive_name("a.exe") && !is_archive_name("a.raw") && !is_archive_name("zip"));
    fs::remove_all(root);
    std::printf("add_files_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
