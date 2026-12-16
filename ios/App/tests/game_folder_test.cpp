// Host-only test of GameFolder.cpp using throw-away directories with empty/placeholder files (no game data).
#include "../GameFolder.h"

#include <cstdio>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;
using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static void touch(const fs::path& p, size_t bytes = 0) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << std::string(bytes, 'x');
}

int main() {
    const fs::path root = fs::temp_directory_path() / "via_game_folder_test";
    fs::remove_all(root);

    {  // package folder with shaders.rpf and an exe: ready
        const fs::path d = root / "a";
        touch(d / "shaders.rpf", 16);
        touch(d / "Game.EXE");
        const Scan s = scan_game_folder(d.string());
        CHECK(s.layout == Layout::XboxPackage);
        CHECK(s.package_dir == d.string());
        CHECK(s.shaders_rpf_bytes == 16);
        CHECK(s.executables.size() == 1);
        CHECK(s.ready());
    }
    {  // the user picked the parent: the package is one level down
        const fs::path d = root / "b";
        touch(d / "Package" / "SHADERS.RPF", 8);
        touch(d / "Package" / "run.exe");
        const Scan s = scan_game_folder(d.string());
        CHECK(s.ready());
        CHECK(s.package_dir == (d / "Package").string());
    }
    {  // exe beside the package folder, not inside it
        const fs::path d = root / "c";
        touch(d / "Package" / "shaders.rpf", 8);
        touch(d / "title.exe");
        const Scan s = scan_game_folder(d.string());
        CHECK(s.ready());
        CHECK(s.executables.size() == 1);
    }
    {  // shaders.rpf but no exe: found, not ready, says why
        const fs::path d = root / "d";
        touch(d / "shaders.rpf", 8);
        const Scan s = scan_game_folder(d.string());
        CHECK(s.layout == Layout::XboxPackage);
        CHECK(!s.ready());
        CHECK(s.problems.size() == 1);
    }
    {  // an empty shaders.rpf does not count
        const fs::path d = root / "e";
        touch(d / "shaders.rpf", 0);
        touch(d / "g.exe");
        CHECK(!scan_game_folder(d.string()).ready());
        CHECK(scan_game_folder(d.string()).layout == Layout::NotFound);
    }
    {  // unrelated folder, and a path that is not a folder
        const fs::path d = root / "f";
        touch(d / "readme.txt", 3);
        const Scan s = scan_game_folder(d.string());
        CHECK(s.layout == Layout::NotFound && !s.ready() && !s.problems.empty());
        CHECK(!scan_game_folder((d / "readme.txt").string()).ready());
        CHECK(!scan_game_folder((root / "missing").string()).ready());
    }
    fs::remove_all(root);
    std::printf("game_folder_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
