#include "GameParts.h"

#include "GameFolder.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>

namespace fs = std::filesystem;

namespace via::app {
namespace {

constexpr uint64_t kProgramBytes = 120181760;

struct Known {
    const char* path;
    uint64_t bytes;
    Part part;
};
constexpr Known kFiles[] = {
#include "GameParts.inc"
};

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

struct Found {
    std::string path;  // from the folder that was looked through, as it is written on the disk
    uint64_t bytes = 0;
};

// Every data file under `root`, by its path in lower case.
std::map<std::string, Found> data_files(const fs::path& root) {
    std::map<std::string, Found> out;
    std::error_code ec;
    size_t looked = 0;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && ++looked < 200000; it.increment(ec)) {
        if (it.depth() > 8) it.disable_recursion_pending();
        const std::string kind = lower(it->path().extension().string());
        std::error_code e2;
        if ((kind != ".rpf" && kind != ".ttpf") || !it->is_regular_file(e2)) continue;
        const uint64_t bytes = it->file_size(e2);
        const std::string path = it->path().lexically_relative(root).generic_string();
        if (!e2) out[lower(path)] = {path, bytes};
    }
    return out;
}

std::string name_of(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string right_key(const std::string& path) { return lower(right_name(name_of(path))); }

int times_known(const std::string& name) {
    return static_cast<int>(std::count_if(std::begin(kFiles), std::end(kFiles), [&](const Known& k) { return name_of(k.path) == name; }));
}
bool is_place(const std::string& path) {
    return std::any_of(std::begin(kFiles), std::end(kFiles), [&](const Known& k) { return path == k.path; });
}

// `known` under another folder or name. Of names that the game has several times only the size tells them apart.
const Found* elsewhere(const std::map<std::string, Found>& files, const Known& known) {
    const std::string name = name_of(known.path);
    const bool once = times_known(name) == 1;
    const Found* best = nullptr;
    for (const auto& [path, f] : files)
        if (right_key(path) == name && !is_place(path) && (f.bytes == known.bytes || (once && f.bytes)) && (!best || f.bytes == known.bytes)) best = &f;
    return best;
}

// Archives are packed or sealed, so no stretch of theirs is all zeros: that is room which a download set aside and did not fill.
bool hollow(const std::string& path, uint64_t bytes) {
    constexpr int kSpots = 12;
    constexpr size_t kPiece = 4096;
    if (bytes < kSpots * kPiece * 4) return false;
#if defined(__APPLE__) && defined(SF_DATALESS)
    struct stat st;
    if (::stat(path.c_str(), &st) == 0 && (st.st_flags & SF_DATALESS)) return false;  // in iCloud: reading would fetch it
#endif
    std::ifstream f(path, std::ios::binary);
    char piece[kPiece];
    int zero = 0;
    for (int i = 0; i < kSpots; ++i) {
        f.seekg(static_cast<std::streamoff>(bytes / kSpots * static_cast<uint64_t>(i)));
        if (!f.read(piece, kPiece)) return false;
        const bool empty = std::all_of(piece, piece + kPiece, [](char c) { return !c; });
        if (empty && !i) return true;  // not even its head
        zero += empty;
    }
    return zero >= 3;
}

bool is_known_release(const std::string& program) {
    std::error_code ec;
    return fs::file_size(program, ec) == kProgramBytes && !ec;
}

std::string size_text(uint64_t bytes) {
    char b[32];
    const double n = static_cast<double>(bytes);
    if (bytes >= 100000000) std::snprintf(b, sizeof b, "%.1f GB", n / 1e9);
    else if (bytes >= 100000) std::snprintf(b, sizeof b, "%.1f MB", n / 1e6);
    else std::snprintf(b, sizeof b, "%llu bytes", static_cast<unsigned long long>(bytes));
    return b;
}

}  // namespace

const char* held_by(Part p) {
    switch (p) {
        case Part::Start: return "what the game starts with";
        case Part::Picture: return "all that it draws with";
        case Part::Rules: return "how the game works";
        case Part::City: return "the city";
        case Part::Textures: return "surfaces";
        case Part::Story: return "the story";
        case Part::Movement: return "movements";
        case Part::Paths: return "the ways of people and cars";
        case Part::Minigames: return "minigames";
        case Part::Sound: return "the sound";
        case Part::Films: return "the films";
    }
    return "";
}

bool FileReport::only_sound_or_films() const {
    return !faults.empty() && std::all_of(faults.begin(), faults.end(), [](const FileFault& f) { return f.part == Part::Sound || f.part == Part::Films; });
}

FileReport check_files(const std::string& package_dir, const std::string& program, bool inside, const std::function<bool()>& stop) {
    FileReport r;
    if (!is_known_release(program)) return r;
    r.known = true;
    r.inside = inside;
    r.files = static_cast<int>(std::size(kFiles));
    const std::map<std::string, Found> files = data_files(package_dir);
    for (const Known& k : kFiles) {
        if (stop && stop()) break;
        using Kind = FileFault::Kind;
        FileFault fault{k.path, k.part, Kind::Missing, 0, k.bytes, {}};
        const auto it = files.find(k.path);
        if (it == files.end()) {
            if (const Found* other = elsewhere(files, k)) fault.kind = Kind::Elsewhere, fault.has = other->bytes, fault.found = other->path;
        } else {
            fault.has = it->second.bytes;
            if (!fault.has) fault.kind = Kind::Empty;
            else if (fault.has < k.bytes) fault.kind = Kind::Short;
            else if (fault.has > k.bytes) fault.kind = Kind::OtherSize;
            else if (inside && hollow((fs::path(package_dir) / it->second.path).string(), k.bytes)) fault.kind = Kind::Hollow;
            else continue;
        }
        r.faults.push_back(std::move(fault));
    }
    std::stable_sort(r.faults.begin(), r.faults.end(), [](const FileFault& a, const FileFault& b) { return a.part < b.part; });
    return r;
}

std::string fault_text(const FileFault& f) {
    const std::string name = (times_known(name_of(f.file)) > 1 ? f.file : name_of(f.file)) + " (" + held_by(f.part) + ")";
    switch (f.kind) {
        case FileFault::Kind::Missing: return name + " is missing";
        case FileFault::Kind::Elsewhere:
            return name + (f.found.find('/') == std::string::npos && f.file.find('/') == std::string::npos ? " is called \u201c" + f.found + "\u201d here"
                           : f.file.find('/') == std::string::npos ? " belongs beside the .exe, not in " + f.found.substr(0, f.found.rfind('/'))
                                                                   : " belongs in the folder " + f.file.substr(0, f.file.rfind('/')));
        case FileFault::Kind::Empty: return name + " is empty";
        case FileFault::Kind::Short: return name + " is not whole: " + size_text(f.has) + " of " + size_text(f.needs);
        case FileFault::Kind::OtherSize: return name + " is another file: " + size_text(f.has) + " in place of " + size_text(f.needs);
        case FileFault::Kind::Hollow: return name + " is empty inside: its copy or download was not finished";
    }
    return name;
}

std::string faults_text(const FileReport& r, size_t most) {
    std::string out;
    const size_t shown = r.faults.size() <= most ? r.faults.size() : most - 1;
    for (size_t i = 0; i < shown; ++i) out += (i ? "\n" : "") + fault_text(r.faults[i]) + ".";
    if (shown < r.faults.size()) out += "\nAnd " + std::to_string(r.faults.size() - shown) + " more files.";
    return out;
}

std::vector<std::string> put_in_place(const std::string& root, const std::string& package_dir, const std::string& program) {
    std::vector<std::string> done;
    if (!is_known_release(program)) return done;
    const fs::path package = fs::path(package_dir).lexically_normal(), top = fs::path(root).lexically_normal();
    std::map<std::string, Found> files = data_files(top);
    // Their places are counted from the package's folder, the search from the root above it.
    std::string before = lower(package.lexically_relative(top).generic_string());
    before = before == "." ? "" : before + "/";
    const auto there = [&](const Known& k) {
        const auto it = files.find(before + k.path);
        return it != files.end() && it->second.bytes;
    };
    for (const Known& k : kFiles) {
        if (there(k)) continue;
        const std::string name = name_of(k.path);
        const bool once = times_known(name) == 1;
        auto best = files.end();
        for (auto it = files.begin(); it != files.end(); ++it) {
            const std::string& path = it->first;
            if (right_key(path) != name || !(it->second.bytes == k.bytes || (once && it->second.bytes))) continue;
            if (path.compare(0, before.size(), before) == 0 && is_place(path.substr(before.size()))) continue;
            if (best == files.end() || it->second.bytes == k.bytes) best = it;
        }
        if (best == files.end()) continue;
        // Folders that are there already in another letter case are used.
        fs::path to = package;
        const fs::path place(k.path);
        std::error_code ec;
        for (const fs::path& folder : place.parent_path()) {
            fs::path next = to / folder;
            for (fs::directory_iterator it(to, ec), end; !ec && it != end; it.increment(ec))
                if (lower(it->path().filename().string()) == folder.string()) next = it->path();
            to = next;
            fs::create_directory(to, ec);
        }
        fs::rename(top / best->second.path, to / place.filename(), ec);
        if (ec) continue;
        done.push_back(best->second.path + " -> " + k.path);
        Found moved = best->second;
        moved.path = (to / place.filename()).lexically_relative(top).generic_string();
        files.erase(best);
        files[before + k.path] = moved;
    }
    return done;
}

}  // namespace via::app
