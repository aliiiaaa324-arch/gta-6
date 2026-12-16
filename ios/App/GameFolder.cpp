#include "GameFolder.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace via::app {
namespace {

bool iequals(const std::string& a, const std::string& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

bool is_exe(const fs::path& p) {
    std::string e = p.extension().string();
    return iequals(e, ".exe");
}

// A regular, non-empty shaders.rpf directly inside `dir` (any letter case); returns its size or 0.
uint64_t find_shaders_rpf(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        if (!iequals(it->path().filename().string(), "shaders.rpf")) continue;
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        const auto size = it->file_size(e2);
        return e2 ? 0 : static_cast<uint64_t>(size);
    }
    return 0;
}

void collect_exes(const fs::path& dir, std::vector<std::string>* out) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !e2 && is_exe(it->path())) out->push_back(it->path().string());
    }
    std::sort(out->begin(), out->end());
}

}  // namespace

Scan scan_game_folder(const std::string& dir) {
    Scan s;
    std::error_code ec;
    const fs::path root(dir);
    if (!fs::is_directory(root, ec)) {
        s.problems.push_back("The selected item is not a folder.");
        return s;
    }

    // The folder itself, then each immediate sub-folder.
    std::vector<fs::path> candidates{root};
    for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2) && !e2) candidates.push_back(it->path());
    }
    std::sort(candidates.begin() + 1, candidates.end());

    for (const auto& c : candidates) {
        const uint64_t size = find_shaders_rpf(c);
        if (!size) continue;
        s.layout = Layout::XboxPackage;
        s.package_dir = c.string();
        s.shaders_rpf_bytes = size;
        break;
    }
    if (s.layout != Layout::XboxPackage) {
        s.problems.push_back("shaders.rpf was not found in the folder or its sub-folders. Pick the Xbox package folder "
                             "(the one that directly contains shaders.rpf).");
        return s;
    }

    // The executable can sit in the package folder or beside it (README: --exe is "the game's executable file").
    collect_exes(fs::path(s.package_dir), &s.executables);
    if (s.executables.empty() && fs::path(s.package_dir) != root) collect_exes(root, &s.executables);
    if (s.executables.empty())
        s.problems.push_back("No .exe file was found next to the package. Pick the folder that also holds the game's "
                             "executable, or add it to the folder.");
    return s;
}

}  // namespace via::app
