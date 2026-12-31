#pragma once

// Single files and folders the person adds to a game that lies in the app's storage, one after the other as they come by them: the .exe today,
// an .rpf tomorrow. What was picked is only read. Plain C++, no Foundation: tests/add_files_test.cpp.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace via::app {

struct Added {
    int files = 0;
    std::uint64_t bytes = 0;
    bool cancelled = false;
    std::string error;                 // why it stopped, for the person; what was copied before stays
    std::vector<std::string> places;   // of the files, under the game's folder
    bool ok() const { return error.empty() && !cancelled; }
};

using AddProgress = std::function<bool(std::uint64_t done, std::uint64_t all, const std::string& name)>;  // false: stop

bool is_archive_name(const std::string& path);  // .zip, .rar, .r00, .7z: these are unpacked, not added

// Copies `from` into the folder `into`. A folder keeps its name and goes into one of the same name that is there, in any letter case. A file
// that is there already is replaced once the new one is whole. One that a download numbered goes by its right name (right_name, GameFolder.h).
Added add_files(const std::vector<std::string>& from, const std::string& into, const AddProgress& progress = {});

}  // namespace via::app
