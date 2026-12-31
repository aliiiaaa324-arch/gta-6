#pragma once

// Checks a folder the user picked in the Files app against the layout the engine reads (README.md, "Setup"): the
// package folder directly contains shaders.rpf, and the game's executable is a .exe file (any name), which can lie anywhere in what was
// picked: the engine tells the title that it lies beside the .rpf files (host/src/main.cpp). A copy without shaders.rpf can be started too;
// the person is warned. Pure C++20 so it
// is tested on any host; the UIKit app only calls it. Of the game files only the .exe's list of libraries is read, and none is changed.

#include <cstdint>
#include <string>
#include <vector>

namespace via::app {

enum class Layout {
    XboxPackage,  // shaders.rpf found, or at least other .rpf files
    NotFound      // nothing recognisable under the folder
};

struct Scan {
    Layout layout = Layout::NotFound;
    std::string package_dir;                // the folder that directly contains shaders.rpf; without that file, the .exe or other .rpf files
    std::vector<std::string> executables;   // *.exe files in package_dir, or else beside it, or else elsewhere; the game's own first
    uint64_t shaders_rpf_bytes = 0;
    std::vector<std::string> problems;      // human-readable reasons the folder is not ready
    std::vector<std::string> starts;        // names of the files found that start the game: the .exe, shaders.rpf, and of the next line what is there
    std::vector<std::string> missing;       // files of a complete copy that the game cannot do without, and that are not there
    // Translated shaders that a computer made (tools/ios/build_shader_corpus.py writes them to OUT/apple/spirv: the folder with the
    // translator's index.json), found anywhere up to four levels under the picked folder. Empty when there are none, as in every game as
    // it is: the app makes its own then (UI/Shaders.h).
    std::string shader_dir;
    bool shader_native_hashes = false;      // native_hashes.txt beside index.json (the native pipeline states need it)
    uint64_t shader_index_bytes = 0;        // size of index.json
    // Beside shader_dir, where the engine looks (host/src/ios_metal_route.h, shims_gdk/src/dstorage.cpp):
    bool metal_texts = false;               // ../metal/runs/main/manifest.tsv: the run uses the Metal renderer, the one that draws the world on a Mac
    bool texture_profile = false;           // ../bcpack/history.bcph: how packed BC7 and BC6H textures are unpacked. The app makes a missing one
    // The files that start the game are there. How large the copy is, or what else is in it, does not count.
    bool ready() const { return layout == Layout::XboxPackage && !executables.empty() && problems.empty(); }
    bool brings_shaders() const { return metal_texts && shader_native_hashes; }  // all that the Metal renderer needs
};

// Looks in `dir` and in its sub-folders down to `package_depth` levels, shallowest first (a user often picks the parent of the package
// folder: depth 1, the default). A folder this app unpacked from an archive can hold the package deeper (Releases/2026/Build/...), so
// the app asks for more levels there. At most 3000 folders are looked at.
Scan scan_game_folder(const std::string& dir, int package_depth = 1);

// For the head of a run's log: "start files: shaders.rpf 12 bytes, appdata0.rpf missing, ...", the files the game stops itself without. An
// empty one is as good as missing. run_end() (RunLog.h) reads it.
inline constexpr const char* kStartFilesLine = "start files: ";
std::string start_files_line(const std::string& package_dir, const std::string& program);

// The name of a file of the game without the number that a second download gave it: "shaders(2).rpf" and "shaders 2.rpf" are shaders.rpf.
// Every other name stays as it is.
std::string right_name(const std::string& file);

// Gives the files that lie in `dir` their right names, unless one is there already under it. Only for the app's own storage. Returns what
// was done, "old name -> new name".
std::vector<std::string> put_names_right(const std::string& dir);

// The libraries in the import table of a Windows program or library, as they are written there; none when it cannot be read.
std::vector<std::string> imported_libraries(const std::string& program);

// Below this the app says that storage is low. The translated shaders, the caches of a run, the title's saves and the log are written into
// the app's own storage; the game folder is only read.
constexpr uint64_t kLowFreeBytes = 5ull << 30;

}  // namespace via::app
