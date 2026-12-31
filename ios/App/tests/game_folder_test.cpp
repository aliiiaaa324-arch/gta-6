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

// The headers of a 64-bit Windows image that takes something from these libraries.
static void program(const fs::path& p, const std::vector<std::string>& libraries) {
    constexpr uint32_t kPe = 0x80, kAddress = 0x3000, kAt = 0x400;
    std::string s(kAt, '\0');
    const auto put = [&](size_t at, uint32_t v, int bytes = 4) {
        for (int i = 0; i < bytes; ++i) s[at + static_cast<size_t>(i)] = static_cast<char>(v >> 8 * i);
    };
    s.replace(0, 2, "MZ");
    put(60, kPe);
    s.replace(kPe, 4, std::string("PE\0\0", 4));
    put(kPe + 4 + 2, 2, 2);             // sections
    put(kPe + 4 + 16, 240, 2);          // the size of the optional header
    put(kPe + 24, 0x20b, 2);
    put(kPe + 24 + 112 + 8, kAddress);  // the import table
    const size_t sections = kPe + 24 + 240;
    put(sections + 12, 0x1000), put(sections + 16, 0x100), put(sections + 20, 0x200);
    put(sections + 40 + 12, kAddress), put(sections + 40 + 16, 0x1000), put(sections + 40 + 20, kAt);
    std::string names;
    std::string table((libraries.size() + 1) * 20, '\0');
    for (size_t i = 0; i < libraries.size(); ++i) {
        const uint32_t at = static_cast<uint32_t>(kAddress + table.size() + names.size());
        for (int b = 0; b < 4; ++b) table[i * 20 + 12 + static_cast<size_t>(b)] = static_cast<char>(at >> 8 * b);
        names += libraries[i] + '\0';
    }
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s << table << names;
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
    {  // the game's own executable: the files it stops itself without are named, and it can be started all the same
        const fs::path d = root / "whole";
        touch(d / "shaders.rpf", 8);
        touch(d / "Game_Scarlett_Master.exe");
        CHECK(scan_game_folder(d.string()).missing == (std::vector<std::string>{"appdata0.rpf", "data/ttdb/graphics/ttdb_graphics.ttpf"}));
        touch(d / "APPDATA0.rpf", 0);  // a copy that never got going
        CHECK(scan_game_folder(d.string()).missing.size() == 2);
        CHECK(start_files_line(d.string(), "") == "start files: shaders.rpf 8 bytes, appdata0.rpf missing, data/ttdb/graphics/ttdb_graphics.ttpf missing\n");
        touch(d / "APPDATA0.rpf", 3);
        CHECK(start_files_line(d.string(), "") == "start files: shaders.rpf 8 bytes, appdata0.rpf 3 bytes, data/ttdb/graphics/ttdb_graphics.ttpf missing\n");
        touch(d / "Data" / "ttdb" / "ttdb_graphics.ttpf", 1);  // not where it belongs
        const Scan s = scan_game_folder(d.string());
        CHECK(s.ready() && s.missing == std::vector<std::string>{"data/ttdb/graphics/ttdb_graphics.ttpf"});
        CHECK(s.starts == (std::vector<std::string>{"Game_Scarlett_Master.exe", "shaders.rpf", "appdata0.rpf"}));
        touch(d / "Data" / "ttdb" / "Graphics" / "ttdb_graphics.ttpf", 1);
        CHECK(scan_game_folder(d.string()).missing.empty());
        touch(d / "other" / "shaders.rpf", 8);
        touch(d / "other" / "Game.exe");
        CHECK(scan_game_folder((d / "other").string()).missing.empty());  // another program
    }
    {  // the libraries that the program and the game's own libraries need are named when they are not there
        const fs::path d = root / "libraries";
        const std::string exe = (d / "Title.exe").string();
        touch(d / "shaders.rpf", 8);
        program(exe, {"KERNEL32.dll", "MSVCP140.dll", "d3d12_xs.dll", "VCRUNTIME140_1.dll", "libHttpClient.GDK.dll", "msvcp140.DLL"});
        CHECK((imported_libraries(exe) == std::vector<std::string>{"KERNEL32.dll", "MSVCP140.dll", "d3d12_xs.dll", "VCRUNTIME140_1.dll", "libHttpClient.GDK.dll", "msvcp140.DLL"}));
        CHECK((scan_game_folder(d.string()).missing == std::vector<std::string>{"libhttpclient.gdk.dll", "msvcp140.dll", "vcruntime140_1.dll"}));
        CHECK(scan_game_folder(d.string()).ready());
        touch(d / "msvcp140.dll", 0);  // a copy that never got going
        program(d / "LibHttpClient.GDK.dll", {"XCurl.dll", "MSVCP140.dll"});
        CHECK((scan_game_folder(d.string()).missing == std::vector<std::string>{"msvcp140.dll", "vcruntime140_1.dll", "xcurl.dll"}));
        CHECK(start_files_line(d.string(), exe).ends_with("ttdb_graphics.ttpf missing, msvcp140.dll missing, vcruntime140_1.dll missing, xcurl.dll missing\n"));
        for (const char* name : {"msvcp140.dll", "vcruntime140_1.dll", "XCurl.dll"}) program(d / name, {"KERNEL32.dll"});
        CHECK(scan_game_folder(d.string()).missing.empty());
        program(exe, {"KERNEL32.dll", "MSVCP140.dll", "amd_fidelityfx_loader_xbox.dll"});
        CHECK(scan_game_folder(d.string()).missing.empty());  // the app's own upscaler answers for that one
        fs::create_directories(d / "bin");
        fs::rename(exe, d / "bin" / "Title.exe");  // beside the program is as good as beside the package
        fs::rename(d / "XCurl.dll", d / "bin" / "XCurl.dll");
        CHECK(scan_game_folder(d.string()).missing.empty());
        // no program, or one that is cut short anywhere: nothing is claimed
        std::ifstream whole(d / "bin" / "Title.exe", std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(whole)), std::istreambuf_iterator<char>());
        for (size_t n = 0; n < bytes.size(); n += 7) {
            std::ofstream(d / "cut.exe", std::ios::binary) << bytes.substr(0, n);
            CHECK(imported_libraries((d / "cut.exe").string()).size() <= 6);
        }
        std::string wild = bytes;
        for (size_t at = 0; at < wild.size(); at += 3) {
            wild[at] = static_cast<char>(0xff);
            std::ofstream(d / "cut.exe", std::ios::binary) << wild;
            CHECK(imported_libraries((d / "cut.exe").string()).size() <= 512);
        }
        CHECK(imported_libraries((d / "shaders.rpf").string()).empty() && imported_libraries((d / "nothing").string()).empty() && imported_libraries(d.string()).empty());
    }
    {  // what a second download calls a file
        const std::pair<const char*, const char*> kNames[] = {
            {"game_scarlett_master(7).exe", "game_scarlett_master.exe"}, {"Shaders (2).RPF", "Shaders.RPF"}, {"shaders 2.rpf", "shaders.rpf"},
            {"appdata0-1.rpf", "appdata0.rpf"}, {"appdata0(1).rpf", "appdata0.rpf"}, {"ttdb_graphics(12).ttpf", "ttdb_graphics.ttpf"},
            {"msvcp140 2.dll", "msvcp140.dll"}, {"msvcp140_1.dll", "msvcp140_1.dll"}, {"vcruntime140_1(3).dll", "vcruntime140_1.dll"},
            {"common 2.rpf", "common 2.rpf"}, {"common(2).rpf", "common.rpf"}, {"appdata0.rpf", "appdata0.rpf"}, {"x64a.rpf", "x64a.rpf"},
            {"(1).rpf", "(1).rpf"}, {"a(1234).rpf", "a(1234).rpf"}, {"a().rpf", "a().rpf"}, {"a(1.rpf", "a(1.rpf"}, {"Game(1).zip", "Game(1).zip"}, {"", ""}, {".rpf", ".rpf"}, {"1.rpf", "1.rpf"},
        };
        for (const auto& [name, right] : kNames) CHECK(right_name(name) == right);
        const fs::path d = root / "numbered";
        touch(d / "shaders(1).rpf", 8);
        touch(d / "game_scarlett_master(7).exe", 5);
        touch(d / "appdata0.rpf", 5);
        touch(d / "appdata0(2).rpf", 6);  // which of the two is right is the person's to say
        CHECK(scan_game_folder(d.string()).starts == (std::vector<std::string>{"game_scarlett_master(7).exe", "appdata0.rpf"}));  // the number does not hide the program
        CHECK((put_names_right(d.string()) == std::vector<std::string>{"game_scarlett_master(7).exe -> game_scarlett_master.exe", "shaders(1).rpf -> shaders.rpf"}));
        CHECK(fs::file_size(d / "appdata0.rpf") == 5 && fs::exists(d / "appdata0(2).rpf") && put_names_right(d.string()).empty());
        CHECK(scan_game_folder(d.string()).starts == (std::vector<std::string>{"game_scarlett_master.exe", "shaders.rpf", "appdata0.rpf"}));
        CHECK(put_names_right((d / "nothing").string()).empty());
    }
    {  // shaders.rpf but no exe: found, not ready, says why
        const fs::path d = root / "d";
        touch(d / "shaders.rpf", 8);
        const Scan s = scan_game_folder(d.string());
        CHECK(s.layout == Layout::XboxPackage);
        CHECK(!s.ready());
        CHECK(s.problems.size() == 1);
        // the .exe is there, but not where it can be used: the message says where it is
        const auto says = [&](const std::string& text) {
            const Scan now = scan_game_folder(d.string());
            return !now.ready() && now.problems.size() == 1 && now.problems[0].find(text) != std::string::npos;
        };
        CHECK(says("is missing"));
        touch(d / ".Game.exe.icloud");
        CHECK(says("still in iCloud"));
        fs::remove(d / ".Game.exe.icloud");
        touch(d / "Game.exe.txt");
        CHECK(says("Rename it"));
        touch(d / "Extra" / "bin" / "Game.exe", 50);  // wherever it lies
        touch(d / "Extra" / "bin" / "helper.exe", 5);
        CHECK(scan_game_folder(d.string()).ready() && scan_game_folder(d.string()).executables.front() == (d / "Extra" / "bin" / "Game.exe").string());
        touch(d / "crash.exe", 5);
        touch(d / "Setup.exe", 9);
        CHECK(scan_game_folder(d.string()).executables == (std::vector<std::string>{(d / "Setup.exe").string(), (d / "crash.exe").string()}));  // the largest first
        touch(d / "Game_Scarlett_Master.exe", 1);
        CHECK(scan_game_folder(d.string()).executables.front() == (d / "Game_Scarlett_Master.exe").string());
    }
    {  // no shaders.rpf: it can be started, and what is missing is said
        const fs::path d = root / "without";
        touch(d / "Game" / "data" / "a.rpf", 8);
        CHECK(scan_game_folder(d.string()).layout == Layout::NotFound && scan_game_folder(d.string(), 4).layout == Layout::XboxPackage);
        CHECK(!scan_game_folder(d.string(), 4).ready());
        touch(d / "Game" / "Title.exe");
        const Scan s = scan_game_folder(d.string(), 4);
        CHECK(s.ready() && s.package_dir == (d / "Game").string() && s.missing == std::vector<std::string>{"shaders.rpf"} && s.starts == std::vector<std::string>{"Title.exe"});
        touch(d / "Game" / "shaders.rpf", 8);
        CHECK(scan_game_folder(d.string(), 4).ready() && scan_game_folder(d.string(), 4).missing.empty());
        touch(root / "other" / "bin" / "Title.exe");
        touch(root / "other" / "files" / "b.rpf", 8);
        CHECK(scan_game_folder((root / "other").string()).ready() && scan_game_folder((root / "other").string()).package_dir == (root / "other" / "files").string());
        touch(root / "program" / "Title.exe");
        CHECK(!scan_game_folder((root / "program").string()).ready());
    }
    {  // a partial package before the whole one: the one with the .exe counts
        const fs::path d = root / "two";
        touch(d / "A" / "shaders.rpf", 8);
        touch(d / "B" / "shaders.rpf", 9);
        CHECK(scan_game_folder(d.string()).package_dir == (d / "A").string());
        touch(d / "B" / "Game.exe");
        CHECK(scan_game_folder(d.string()).ready() && scan_game_folder(d.string()).package_dir == (d / "B").string());
    }
    {  // an empty shaders.rpf does not count
        const fs::path d = root / "e";
        touch(d / "shaders.rpf", 0);
        touch(d / "g.exe");
        CHECK(!scan_game_folder(d.string()).ready());
        CHECK(scan_game_folder(d.string()).layout == Layout::NotFound);  // nor as any other .rpf
    }
    {  // unrelated folder, and a path that is not a folder
        const fs::path d = root / "f";
        touch(d / "readme.txt", 3);
        const Scan s = scan_game_folder(d.string());
        CHECK(s.layout == Layout::NotFound && !s.ready() && !s.problems.empty());
        CHECK(!scan_game_folder((d / "readme.txt").string()).ready());
        CHECK(!scan_game_folder((root / "missing").string()).ready());
    }
    {  // translated shaders: found where tools/setup.sh puts them, however deep (up to four levels), the shallowest first
        const fs::path d = root / "h";
        touch(d / "Package" / "shaders.rpf", 8);
        touch(d / "Package" / "g.exe");
        CHECK(scan_game_folder(d.string()).shader_dir.empty());  // none yet: not an error, the folder is still ready
        CHECK(scan_game_folder(d.string()).ready());
        touch(d / "shaders_vk" / "apple" / "spirv" / "index.json", 100);
        touch(d / "shaders_vk" / "apple" / "spirv" / "fspx" / "a.spv", 4);
        Scan s = scan_game_folder(d.string());
        CHECK(s.shader_dir == (d / "shaders_vk" / "apple" / "spirv").string());
        CHECK(!s.shader_native_hashes && s.shader_index_bytes == 100);
        CHECK(!s.metal_texts && !s.texture_profile);
        touch(d / "shaders_vk" / "apple" / "metal" / "runs" / "main" / "manifest.tsv", 10);
        CHECK(scan_game_folder(d.string()).metal_texts && !scan_game_folder(d.string()).texture_profile);
        touch(d / "shaders_vk" / "apple" / "bcpack" / "history.bcph", 10);
        CHECK(scan_game_folder(d.string()).texture_profile);
        CHECK(s.ready());
        touch(d / "shaders_vk" / "apple" / "spirv" / "native_hashes.txt", 10);
        s = scan_game_folder(d.string());
        CHECK(s.shader_native_hashes);
        // a second corpus nearer the top wins over a deeper one
        touch(d / "spirv" / "index.json", 7);
        s = scan_game_folder(d.string());
        CHECK(s.shader_dir == (d / "spirv").string() && s.shader_index_bytes == 7);
    }
    {  // two at the same depth: the one with native_hashes.txt, then the one called spirv
        const fs::path d = root / "i";
        touch(d / "shaders.rpf", 8);
        touch(d / "g.exe");
        touch(d / "a" / "index.json", 1);
        touch(d / "b" / "index.json", 1);
        touch(d / "b" / "native_hashes.txt", 1);
        touch(d / "spirv" / "index.json", 1);
        CHECK(scan_game_folder(d.string()).shader_dir == (d / "b").string());
        fs::remove(d / "b" / "native_hashes.txt");
        CHECK(scan_game_folder(d.string()).shader_dir == (d / "spirv").string());
    }
    {  // too deep, a directory called index.json, and an index.json that is not in a folder of its own
        const fs::path d = root / "j";
        touch(d / "shaders.rpf", 8);
        touch(d / "g.exe");
        touch(d / "l1" / "l2" / "l3" / "l4" / "l5" / "index.json", 1);
        fs::create_directories(d / "m" / "index.json");
        CHECK(scan_game_folder(d.string()).shader_dir.empty());
        touch(d / "l1" / "l2" / "l3" / "l4" / "index.json", 1);  // four levels down: still found
        CHECK(scan_game_folder(d.string()).shader_dir == (d / "l1" / "l2" / "l3" / "l4").string());
    }
    {  // the corpus is not searched into: a folder with index.json and thousands of files around it is not walked further
        const fs::path d = root / "k";
        touch(d / "shaders.rpf", 8);
        touch(d / "g.exe");
        touch(d / "spirv" / "index.json", 1);
        touch(d / "spirv" / "inner" / "index.json", 1);
        CHECK(scan_game_folder(d.string()).shader_dir == (d / "spirv").string());
    }
    {  // a folder unpacked from an archive can hold the package deeper than one level: the app asks for more levels there
        const fs::path d = root / "n";
        touch(d / "Releases" / "2026" / "Build" / "shaders.rpf", 8);
        touch(d / "Releases" / "2026" / "Build" / "game.exe");
        CHECK(!scan_game_folder(d.string()).ready());      // the default looks one level down only
        CHECK(!scan_game_folder(d.string(), 1).ready());
        CHECK(!scan_game_folder(d.string(), 2).ready());   // two levels: Releases/2026 is not enough
        const Scan s = scan_game_folder(d.string(), 3);
        CHECK(s.ready() && s.package_dir == (d / "Releases" / "2026" / "Build").string());
        CHECK(scan_game_folder(d.string(), 4).ready());
        // the shallowest package wins, and depth 0 means "this folder only"
        touch(d / "Top" / "shaders.rpf", 4);
        touch(d / "Top" / "t.exe");
        const Scan t = scan_game_folder(d.string(), 4);
        CHECK(t.package_dir == (d / "Top").string() && t.shaders_rpf_bytes == 4);
        CHECK(!scan_game_folder(d.string(), 0).ready());
        touch(d / "shaders.rpf", 2);
        CHECK(scan_game_folder(d.string(), 0).layout == Layout::XboxPackage);
        // the executable beside a deep package is found in the picked folder
        const fs::path e = root / "o";
        touch(e / "a" / "b" / "shaders.rpf", 8);
        touch(e / "title.exe");
        CHECK(scan_game_folder(e.string(), 4).ready());
        // a link to a folder is not followed
        const fs::path f = root / "p";
        touch(f / "real" / "x.txt", 1);
        std::error_code ec;
        fs::create_directory_symlink(root / "n", f / "link", ec);
        CHECK(!scan_game_folder(f.string(), 4).ready());
    }
    fs::remove_all(root);
    std::printf("game_folder_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
