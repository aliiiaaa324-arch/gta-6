#pragma once

// Checks a folder the user picked in the Files app against the layout the engine reads (README.md, "Setup"): the
// package folder directly contains shaders.rpf, and the game's executable is a .exe file (any name). Pure C++17 so it
// is tested on any host; the UIKit app only calls it. It never reads, copies or modifies game files beyond stat.

#include <cstdint>
#include <string>
#include <vector>

namespace via::app {

enum class Layout {
    XboxPackage,  // shaders.rpf found: what the engine supports today
    NotFound      // nothing recognisable under the folder
};

struct Scan {
    Layout layout = Layout::NotFound;
    std::string package_dir;                // the folder that directly contains shaders.rpf
    std::vector<std::string> executables;   // *.exe files found in package_dir or beside it
    uint64_t shaders_rpf_bytes = 0;
    std::vector<std::string> problems;      // human-readable reasons the folder is not ready
    bool ready() const { return layout == Layout::XboxPackage && !executables.empty() && problems.empty(); }
};

// Looks in `dir` and in its immediate sub-folders (a user often picks the parent of the package folder).
Scan scan_game_folder(const std::string& dir);

// Free space setup needs for its caches and translated shaders (README.md: about 36 GiB written, refuses below 40).
constexpr uint64_t kRequiredFreeBytes = 40ull << 30;

}  // namespace via::app
