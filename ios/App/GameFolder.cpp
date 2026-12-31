#include "GameFolder.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <system_error>
#include <utility>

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

// The files besides shaders.rpf that the game stops itself without.
constexpr const char* kStartFiles[] = {"appdata0.rpf", "data/ttdb/graphics/ttdb_graphics.ttpf"};

// The size of the file `path` (with '/') under `dir`, its names in any letter case; 0 when it is not there or empty.
uint64_t size_of_file(fs::path dir, const std::string& path) {
    for (size_t from = 0; from <= path.size();) {
        const size_t to = std::min(path.find('/', from), path.size());
        const std::string name = path.substr(from, to - from);
        std::error_code ec;
        fs::path found;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && found.empty(); it.increment(ec))
            if (iequals(it->path().filename().string(), name)) found = it->path();
        if (found.empty()) return 0;
        dir = found;
        from = to + 1;
    }
    std::error_code ec;
    if (!fs::is_regular_file(dir, ec)) return 0;
    const auto size = fs::file_size(dir, ec);
    return ec ? 0 : static_cast<uint64_t>(size);
}

bool holds_rpf(const fs::path& dir) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (iequals(it->path().extension().string(), ".rpf") && it->is_regular_file(e2) && it->file_size(e2) > 0 && !e2) return true;
    }
    return false;
}

constexpr const char* kProgram = "game_scarlett_master.exe";

void collect_exes(const fs::path& dir, std::vector<std::string>* out) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !e2 && is_exe(it->path())) out->push_back(it->path().string());
    }
    // The game's own first, then the largest: a package can hold small helpers.
    std::sort(out->begin(), out->end());
    const auto rank = [](const std::string& p) {
        std::error_code e;
        const auto size = fs::file_size(p, e);
        return std::pair(iequals(fs::path(p).filename().string(), kProgram), e ? 0 : size);
    };
    std::stable_sort(out->begin(), out->end(), [&](const std::string& a, const std::string& b) { return rank(a) > rank(b); });
}

// The nearest .exe up to four levels under `root`. When there is none, a file that was meant to be one: with an ending behind it
// (Game.exe.txt), or iCloud's stand-in for one that is not on the phone (.Game.exe.icloud). "" for neither. At most
// 3000 folders are looked at.
fs::path stray_exe(const fs::path& root) {
    std::vector<fs::path> level{root};
    size_t looked = 0;
    fs::path meant;
    for (int depth = 0; depth <= 4 && !level.empty(); ++depth) {
        std::vector<fs::path> next, found, almost;
        for (const auto& dir : level) {
            if (++looked > 3000) break;
            std::error_code ec;
            for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code e2;
                std::string name = it->path().filename().string();
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (it->is_directory(e2) && !it->is_symlink(e2)) next.push_back(it->path());
                else if (name.ends_with(".exe")) found.push_back(it->path());
                else if (name.find(".exe.") != std::string::npos) almost.push_back(it->path());
            }
        }
        if (!found.empty())
            return *std::max_element(found.begin(), found.end(), [](const fs::path& a, const fs::path& b) {
                std::error_code e;
                return fs::file_size(a, e) < fs::file_size(b, e);
            });
        if (meant.empty() && !almost.empty()) meant = *std::min_element(almost.begin(), almost.end());
        std::sort(next.begin(), next.end());
        level = std::move(next);
    }
    return meant;
}

// The folder that holds the translator's index.json, searched breadth first so that the shallowest wins; of two at the same depth the
// one with native_hashes.txt, then the one called "spirv". A folder that has index.json is not searched further (it holds tens of
// thousands of files). At most 3000 folders are looked at, so a large tree costs a bounded time.
struct Corpus {
    fs::path dir;
    bool native_hashes = false;
    uint64_t index_bytes = 0;
};

bool find_shader_corpus(const fs::path& root, int max_depth, Corpus* out) {
    std::vector<std::pair<fs::path, int>> level{{root, 0}};
    size_t looked = 0;
    while (!level.empty()) {
        std::vector<Corpus> hits;
        std::vector<std::pair<fs::path, int>> next;
        for (const auto& [dir, depth] : level) {
            if (++looked > 3000) break;
            std::error_code ec;
            const fs::path index = dir / "index.json";
            if (fs::is_regular_file(index, ec) && !ec) {
                Corpus c;
                c.dir = dir;
                c.native_hashes = fs::is_regular_file(dir / "native_hashes.txt", ec);
                c.index_bytes = static_cast<uint64_t>(fs::file_size(index, ec));
                hits.push_back(c);
                continue;
            }
            if (depth >= max_depth) continue;
            std::vector<fs::path> kids;
            for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code e2;
                if (it->is_directory(e2) && !e2) kids.push_back(it->path());
            }
            std::sort(kids.begin(), kids.end());
            for (const auto& k : kids) next.emplace_back(k, depth + 1);
        }
        if (!hits.empty()) {
            auto rank = [](const Corpus& c) { return (c.native_hashes ? 2 : 0) + (c.dir.filename() == "spirv" ? 1 : 0); };
            std::stable_sort(hits.begin(), hits.end(), [&](const Corpus& a, const Corpus& b) { return rank(a) > rank(b); });
            *out = hits.front();
            return true;
        }
        if (looked > 3000) return false;
        level = std::move(next);
    }
    return false;
}

}  // namespace

Scan scan_game_folder(const std::string& dir, int package_depth) {
    Scan s;
    std::error_code ec;
    const fs::path root(dir);
    if (!fs::is_directory(root, ec)) {
        s.problems.push_back("The selected item is not a folder.");
        return s;
    }

    // The folder itself, then its sub-folders level by level (each level sorted by name), down to package_depth levels.
    std::vector<fs::path> candidates{root};
    {
        std::vector<fs::path> level{root};
        for (int depth = 0; depth < package_depth && !level.empty() && candidates.size() < 3000; ++depth) {
            std::vector<fs::path> next;
            for (const auto& parent : level) {
                std::vector<fs::path> kids;
                for (fs::directory_iterator it(parent, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
                    std::error_code e2;
                    if (it->is_directory(e2) && !e2 && !it->is_symlink(e2)) kids.push_back(it->path());
                }
                std::sort(kids.begin(), kids.end());
                for (auto& k : kids) {
                    if (candidates.size() >= 3000) break;
                    candidates.push_back(k);
                    next.push_back(std::move(k));
                }
            }
            level = std::move(next);
        }
    }

    // The first with shaders.rpf, or the first that has an .exe with it: a copy can hold a second, partial package.
    for (const auto& c : candidates) {
        const uint64_t size = find_shaders_rpf(c);
        if (!size) continue;
        std::vector<std::string> with;
        collect_exes(c, &with);
        if (s.layout == Layout::XboxPackage && with.empty()) continue;
        s.layout = Layout::XboxPackage;
        s.package_dir = c.string();
        s.shaders_rpf_bytes = size;
        if (!with.empty()) break;
    }
    if (s.layout != Layout::XboxPackage) {  // the .exe's folder when .rpf files lie in it or under it, or else theirs
        const auto with_rpf = std::find_if(candidates.begin(), candidates.end(), holds_rpf);
        if (with_rpf == candidates.end()) {
            s.problems.push_back("There are no .rpf files in the folder or its sub-folders. Pick the folder of the game, the one with its .exe and shaders.rpf.");
            return s;
        }
        s.layout = Layout::XboxPackage;
        s.package_dir = with_rpf->string();
        for (fs::path up = *with_rpf;; up = up.parent_path()) {
            std::vector<std::string> with;
            collect_exes(up, &with);
            if (!with.empty()) {
                s.package_dir = up.string();
                break;
            }
            if (up == root || !up.has_relative_path()) break;
        }
        s.missing.push_back("shaders.rpf");
    }

    Corpus corpus;
    if (find_shader_corpus(root, 4, &corpus)) {
        s.shader_dir = corpus.dir.string();
        s.shader_native_hashes = corpus.native_hashes;
        s.shader_index_bytes = corpus.index_bytes;
        const fs::path beside = corpus.dir.parent_path();
        s.metal_texts = fs::is_regular_file(beside / "metal" / "runs" / "main" / "manifest.tsv", ec);
        s.texture_profile = fs::is_regular_file(beside / "bcpack" / "history.bcph", ec);
    }

    collect_exes(fs::path(s.package_dir), &s.executables);
    if (s.executables.empty() && fs::path(s.package_dir) != root) collect_exes(root, &s.executables);
    const fs::path stray = s.executables.empty() ? stray_exe(root) : fs::path();
    if (!stray.empty() && is_exe(stray)) s.executables.push_back(stray.string());
    if (s.executables.empty()) {
        const std::string name = stray.filename().string(), where = "\u201c" + stray.lexically_relative(root).string() + "\u201d";
        if (stray.empty())
            s.problems.push_back("The game's .exe file is missing, and it is the game itself. Add it with \u201cAdd files\u201d.");
        else if (name.ends_with(".icloud"))
            s.problems.push_back("The game's .exe file is still in iCloud: " + where + ". Download it in the Files app first.");
        else
            s.problems.push_back("The file " + where + " has something behind .exe in its name. Rename it so that it ends with .exe.");
    } else {
        s.starts = {fs::path(s.executables.front()).filename().string()};
        if (s.shaders_rpf_bytes) s.starts.push_back("shaders.rpf");
    }
    if (std::any_of(s.executables.begin(), s.executables.end(), [](const std::string& e) { return iequals(fs::path(e).filename().string(), kProgram); }))
        for (const char* file : kStartFiles) {
            if (size_of_file(s.package_dir, file)) s.starts.push_back(fs::path(file).filename().string());
            else s.missing.push_back(file);
        }
    return s;
}

std::string start_files_line(const std::string& package_dir) {
    std::string line = kStartFilesLine;
    const auto add = [&](const std::string& file, uint64_t size) { line += file + (size ? " " + std::to_string(size) + " bytes, " : " missing, "); };
    add("shaders.rpf", find_shaders_rpf(package_dir));
    for (const char* file : kStartFiles) add(file, size_of_file(package_dir, file));
    line.resize(line.size() - 2);
    return line + "\n";
}

}  // namespace via::app
