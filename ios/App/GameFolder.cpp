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

// Whether `path` (with '/') is a file under `dir`, its names in any letter case.
bool has_file(fs::path dir, const std::string& path) {
    for (size_t from = 0; from <= path.size();) {
        const size_t to = std::min(path.find('/', from), path.size());
        const std::string name = path.substr(from, to - from);
        std::error_code ec;
        fs::path found;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end && found.empty(); it.increment(ec))
            if (iequals(it->path().filename().string(), name)) found = it->path();
        if (found.empty()) return false;
        dir = found;
        from = to + 1;
    }
    std::error_code ec;
    return fs::is_regular_file(dir, ec);
}

void collect_exes(const fs::path& dir, std::vector<std::string>* out) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !e2 && is_exe(it->path())) out->push_back(it->path().string());
    }
    std::sort(out->begin(), out->end());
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

    Corpus corpus;
    if (find_shader_corpus(root, 4, &corpus)) {
        s.shader_dir = corpus.dir.string();
        s.shader_native_hashes = corpus.native_hashes;
        s.shader_index_bytes = corpus.index_bytes;
        const fs::path beside = corpus.dir.parent_path();
        s.metal_texts = fs::is_regular_file(beside / "metal" / "runs" / "main" / "manifest.tsv", ec);
        s.texture_profile = fs::is_regular_file(beside / "bcpack" / "history.bcph", ec);
    }

    // The executable can sit in the package folder or beside it (README: --exe is "the game's executable file").
    collect_exes(fs::path(s.package_dir), &s.executables);
    if (s.executables.empty() && fs::path(s.package_dir) != root) collect_exes(root, &s.executables);
    if (s.executables.empty())
        s.problems.push_back("The game's .exe file is missing. It belongs into the folder that holds shaders.rpf, \u201c" +
                             fs::path(s.package_dir).filename().string() + "\u201d.");
    else
        s.starts = {fs::path(s.executables.front()).filename().string(), "shaders.rpf"};
    if (std::any_of(s.executables.begin(), s.executables.end(), [](const std::string& e) { return iequals(fs::path(e).filename().string(), "game_scarlett_master.exe"); }))
        for (const char* file : {"appdata0.rpf", "data/ttdb/graphics/ttdb_graphics.ttpf"}) {
            if (has_file(s.package_dir, file)) s.starts.push_back(fs::path(file).filename().string());
            else s.missing.push_back(file);
        }
    return s;
}

}  // namespace via::app
