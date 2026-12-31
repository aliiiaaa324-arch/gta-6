#pragma once

// Whether a copy of the game is whole: which of its data files are missing, cut short, empty inside or in another folder, and what each one
// is for. Known for release 1.0.2.1 (GameParts.inc), told by the size of its program; of any other nothing is said here.
//
// Plain C++, no Foundation: tests/game_parts_test.cpp. Reads the names, the sizes and, with `inside`, a few small pieces of each file.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace via::app {

enum class Part { Start, Picture, Rules, City, Textures, Story, Movement, Paths, Minigames, Sound, Films };
const char* held_by(Part p);  // "the sound"

struct FileFault {
    enum class Kind { Missing, Elsewhere, Empty, Short, OtherSize, Hollow };  // Hollow: its full size, but mostly zeros
    std::string file;   // its place in the game's folder
    Part part = Part::Start;
    Kind kind = Kind::Missing;
    uint64_t has = 0, needs = 0;
    std::string found;  // Elsewhere: where it lies instead
    bool operator==(const FileFault&) const = default;
};

struct FileReport {
    bool known = false;  // the release
    int files = 0;       // that it has
    bool inside = false; // looked into them too
    std::vector<FileFault> faults;  // what the game cannot start without comes first
    bool whole() const { return known && faults.empty(); }
    bool only_sound_or_films() const;
};

// `stop` is asked between two files; true ends the check early.
FileReport check_files(const std::string& package_dir, const std::string& program, bool inside, const std::function<bool()>& stop = {});

std::string fault_text(const FileFault& f);  // "audio.rpf (the sound) is not whole: 1.2 GB of 28.5 GB"
// For the person, one line each: all when there are up to `most`, else the first ones and how many more.
std::string faults_text(const FileReport& r, size_t most = 5);

// Moves the known files that lie under `root` in another folder to their places. Only for the app's own storage. Returns "from -> to".
std::vector<std::string> put_in_place(const std::string& root, const std::string& package_dir, const std::string& program);

}  // namespace via::app
