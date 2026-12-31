#include "GameFolder.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace via::app {
namespace {

bool iequals(const std::string& a, const std::string& b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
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

// The libraries that come with the game (loader/src/package.cpp, is_exclusive).
bool is_own_library(const std::string& name) {
    static constexpr std::string_view kOwn[] = {"vcruntime140", "msvcp140", "concrt140", "vccorlib140", "vcomp140", "bink2scarlett", "libhttpclient.gdk", "xcurl", "amd_fidelityfx_"};
    const std::string n = lower(name);
    return n.ends_with(".dll") && std::any_of(std::begin(kOwn), std::end(kOwn), [&](std::string_view own) { return n.starts_with(own); });
}

// iCloud keeps some files of the person's own folders elsewhere, and reading one would hold the app up until it is here.
bool is_elsewhere([[maybe_unused]] const std::string& path) {
#if defined(__APPLE__) && defined(SF_DATALESS)
    struct stat st;
    return ::stat(path.c_str(), &st) == 0 && (st.st_flags & SF_DATALESS) != 0;
#else
    return false;
#endif
}

// The app's own upscaler answers for this one (gta6rt_d3d12_backend_stand_in_upscaler).
bool is_stood_in_for(const std::string& key) { return key == "amd_fidelityfx_loader_xbox.dll"; }

// What the program needs of them, and what those need themselves, that is neither beside it nor in the package.
std::vector<std::string> missing_libraries(const std::string& program, const std::string& package_dir) {
    std::vector<std::pair<std::string, std::string>> there;  // the name in lower case, the path
    for (const fs::path& dir : {fs::path(package_dir), fs::path(program).parent_path()}) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
            const std::string name = lower(it->path().filename().string());
            std::error_code e2;
            if (is_own_library(name) && it->file_size(e2) > 0 && !e2) there.emplace_back(name, it->path().string());
        }
    }
    std::vector<std::string> missing, seen, open{program};
    while (!open.empty()) {
        const std::string file = open.back();
        open.pop_back();
        for (const std::string& name : imported_libraries(file)) {
            const std::string key = lower(name);
            if (!is_own_library(key) || is_stood_in_for(key) || std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
            seen.push_back(key);
            const auto it = std::find_if(there.begin(), there.end(), [&](const auto& t) { return t.first == key; });
            if (it == there.end()) missing.push_back(key);
            else open.push_back(it->second);
        }
    }
    std::sort(missing.begin(), missing.end());
    return missing;
}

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
        return std::pair(iequals(right_name(fs::path(p).filename().string()), kProgram), e ? 0 : size);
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
            s.problems.push_back("The game's .exe file is missing, and it is the game itself. Add it with \u201cAdd data\u201d.");
        else if (name.ends_with(".icloud"))
            s.problems.push_back("The game's .exe file is still in iCloud: " + where + ". Download it in the Files app first.");
        else
            s.problems.push_back("The file " + where + " has something behind .exe in its name. Rename it so that it ends with .exe.");
    } else {
        s.starts = {fs::path(s.executables.front()).filename().string()};
        if (s.shaders_rpf_bytes) s.starts.push_back("shaders.rpf");
    }
    if (std::any_of(s.executables.begin(), s.executables.end(), [](const std::string& e) { return iequals(right_name(fs::path(e).filename().string()), kProgram); }))
        for (const char* file : kStartFiles) {
            if (size_of_file(s.package_dir, file)) s.starts.push_back(fs::path(file).filename().string());
            else s.missing.push_back(file);
        }
    if (!s.executables.empty())
        for (std::string& name : missing_libraries(s.executables.front(), s.package_dir)) s.missing.push_back(std::move(name));
    return s;
}

std::string start_files_line(const std::string& package_dir, const std::string& program) {
    std::string line = kStartFilesLine;
    const auto add = [&](const std::string& file, uint64_t size) { line += file + (size ? " " + std::to_string(size) + " bytes, " : " missing, "); };
    add("shaders.rpf", find_shaders_rpf(package_dir));
    for (const char* file : kStartFiles) add(file, size_of_file(package_dir, file));
    for (const std::string& name : missing_libraries(program, package_dir)) add(name, 0);
    line.resize(line.size() - 2);
    return line + "\n";
}

std::string right_name(const std::string& file) {
    const size_t dot = file.rfind('.');
    if (dot == std::string::npos) return file;
    const std::string ending = file.substr(dot), kind = lower(ending);
    if (kind != ".rpf" && kind != ".exe" && kind != ".dll" && kind != ".ttpf") return file;
    size_t end = dot;
    const bool bracket = end && file[end - 1] == ')';
    if (bracket) --end;
    size_t at = end;
    while (at && std::isdigit(static_cast<unsigned char>(file[at - 1]))) --at;
    if (at == end || end - at > 3 || at < 2) return file;
    const char before = file[at - 1];
    if (bracket ? before != '(' : before != ' ' && before != '-') return file;
    --at;
    if (bracket && at > 1 && file[at - 1] == ' ') --at;
    const std::string name = file.substr(0, at) + ending;
    // A number in brackets comes from a download. After a space or a dash it can belong to the name.
    static constexpr const char* kKnown[] = {kProgram, "shaders.rpf", "appdata0.rpf", "ttdb_graphics.ttpf"};
    return bracket || is_own_library(name) || std::any_of(std::begin(kKnown), std::end(kKnown), [&](const char* known) { return iequals(name, known); }) ? name : file;
}

std::vector<std::string> put_names_right(const std::string& dir) {
    std::vector<std::string> names, done;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_regular_file(e2) && !e2) names.push_back(it->path().filename().string());
    }
    std::sort(names.begin(), names.end());
    for (std::string& name : names) {
        const std::string right = right_name(name);
        if (right == name || std::any_of(names.begin(), names.end(), [&](const std::string& n) { return iequals(n, right); })) continue;
        fs::rename(fs::path(dir) / name, fs::path(dir) / right, ec);
        if (ec) continue;
        done.push_back(name + " -> " + right);
        name = right;
    }
    return done;
}

std::vector<std::string> imported_libraries(const std::string& program) {
    std::vector<std::string> out;
    if (is_elsewhere(program)) return out;
    std::ifstream f(program, std::ios::binary);
    const auto read = [&](uint64_t at, void* to, size_t n) {
        f.clear();
        f.seekg(static_cast<std::streamoff>(at));
        return static_cast<bool>(f.read(static_cast<char*>(to), static_cast<std::streamsize>(n)));
    };
    const auto u32 = [](const unsigned char* p) { return static_cast<uint32_t>(p[0] | p[1] << 8 | p[2] << 16) | static_cast<uint32_t>(p[3]) << 24; };
    // The DOS header, then "PE\0\0", the COFF header, the optional header of a 64-bit image with its table of directories, the sections.
    constexpr size_t kCoff = 4, kOptional = 24, kImports = kOptional + 112 + 8;
    unsigned char dos[64], head[kImports + 8];
    if (!read(0, dos, sizeof dos) || dos[0] != 'M' || dos[1] != 'Z') return out;
    const uint64_t pe = u32(dos + 60);
    if (!read(pe, head, sizeof head) || std::memcmp(head, "PE\0\0", 4) != 0 || head[kOptional] != 0x0b || head[kOptional + 1] != 0x02) return out;
    const size_t sections = std::min<size_t>(head[kCoff + 2] | head[kCoff + 3] << 8, 96);
    const uint64_t table = pe + kOptional + static_cast<uint64_t>(head[kCoff + 16] | head[kCoff + 17] << 8);
    std::vector<unsigned char> rows(sections * 40);
    if (rows.empty() || !read(table, rows.data(), rows.size())) return out;
    const auto offset_of = [&](uint32_t address) -> uint64_t {
        for (size_t i = 0; i < sections; ++i) {
            const unsigned char* s = &rows[i * 40];
            const uint32_t start = u32(s + 12), size = u32(s + 16);
            if (address >= start && address - start < size) return static_cast<uint64_t>(u32(s + 20)) + (address - start);
        }
        return 0;
    };
    const uint64_t list = offset_of(u32(head + kImports));
    for (size_t i = 0; list && i < 512; ++i) {
        unsigned char entry[20];
        if (!read(list + i * sizeof entry, entry, sizeof entry)) break;
        const uint64_t at = offset_of(u32(entry + 12));
        if (!at) break;  // the last one is all zeros
        char name[64] = {};
        f.clear();
        f.seekg(static_cast<std::streamoff>(at));
        f.read(name, sizeof name - 1);
        out.emplace_back(name);
    }
    return out;
}

}  // namespace via::app
