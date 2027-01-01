#include "AddFiles.h"

#include "GameFolder.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <map>
#include <system_error>

#if defined(__APPLE__)
#include <sys/clonefile.h>
#endif

namespace fs = std::filesystem;

namespace via::app {
namespace {

constexpr const char* kPart = ".via-part";
constexpr std::uint64_t kReserve = 1ull << 30;  // left free for the app

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string quoted(const fs::path& p) { return "\u201c" + p.filename().string() + "\u201d"; }

// The entry of `dir` with this name in any letter case, or where it goes.
fs::path in_folder(const fs::path& dir, const std::string& name) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        if (lower(it->path().filename().string()) == lower(name)) return it->path();
    return dir / name;
}

struct Copy {
    fs::path from, to;  // `to` under the game's folder
    std::uint64_t bytes = 0;
};

bool plan(const fs::path& from, const fs::path& to, std::vector<Copy>* out, std::string* error) {
    std::error_code ec;
    if (fs::is_symlink(from, ec)) return true;
    if (fs::is_regular_file(from, ec)) {
        const std::uint64_t bytes = fs::file_size(from, ec);
        if (ec) return *error = quoted(from) + " cannot be read: " + ec.message() + ".", false;
        out->push_back({from, to, bytes});
        return true;
    }
    if (!fs::is_directory(from, ec)) return *error = quoted(from) + " cannot be read.", false;
    fs::directory_iterator it(from, ec), end;
    for (; !ec && it != end; it.increment(ec))
        if (it->path().filename() != ".DS_Store" && !plan(it->path(), to / it->path().filename(), out, error)) return false;
    if (ec) return *error = quoted(from) + " cannot be read: " + ec.message() + ".", false;
    return true;
}

bool within(const fs::path& path, const fs::path& dir) {
    const auto [end, rest] = std::mismatch(dir.begin(), dir.end(), path.begin(), path.end());
    (void)rest;
    return end == dir.end();
}

// Shares the blocks of a file on the same volume, which takes no time and no room.
bool cloned([[maybe_unused]] const fs::path& from, [[maybe_unused]] const fs::path& to) {
#if defined(__APPLE__)
    return clonefile(from.c_str(), to.c_str(), CLONE_NOFOLLOW) == 0;
#else
    return false;
#endif
}

class File {
public:
    File(const fs::path& path, int flags) : fd_(::open(path.c_str(), flags | O_CLOEXEC, 0644)) {}
    ~File() { if (fd_ >= 0) ::close(fd_); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    int get() const { return fd_; }

private:
    int fd_;
};

bool is_game_file(const fs::path& p) {
    const std::string ext = lower(fs::path(right_name(p.filename().string())).extension().string());
    return ext == ".rpf" || ext == ".exe" || ext == ".ttpf" || ext == ".dll";
}

// Every entry under `dir` that is no link, down to `depth` levels below it, folders by folders and in the order of their names. What `see`
// gets a false for ends the walk.
void walk(const fs::path& dir, int depth, const std::function<bool(const fs::path&, bool folder)>& see) {
    std::vector<fs::path> level{dir};
    size_t looked = 0;
    for (int d = 0; d <= depth && !level.empty(); ++d) {
        std::vector<fs::path> next;
        for (const fs::path& folder : level) {
            if (++looked > 3000) return;
            std::error_code ec;
            std::vector<fs::path> entries;
            for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) entries.push_back(it->path());
            std::sort(entries.begin(), entries.end());
            for (const fs::path& e : entries) {
                std::error_code e2;
                if (e.filename().string().starts_with('.') || fs::is_symlink(e, e2)) continue;
                const bool is_folder = fs::is_directory(e, e2);
                if (!is_folder && !fs::is_regular_file(e, e2)) continue;
                if (!see(e, is_folder)) return;
                if (is_folder) next.push_back(e);
            }
        }
        level = std::move(next);
    }
}

std::string reason(const fs::path& name) {
    return errno == ENOSPC ? "The phone ran out of storage space at " + quoted(name) + "." : quoted(name) + " could not be copied: " + std::strerror(errno) + ".";
}

}  // namespace

bool is_archive_name(const std::string& path) {
    const std::string ext = lower(fs::path(path).extension().string());
    return ext == ".zip" || ext == ".rar" || ext == ".7z" || (ext.size() == 4 && ext[1] == 'r' && std::isdigit(static_cast<unsigned char>(ext[2])) && std::isdigit(static_cast<unsigned char>(ext[3])));
}

std::vector<std::vector<std::string>> archive_sets(const std::vector<std::string>& files) {
    std::map<std::string, std::vector<std::string>> sets;
    for (const std::string& f : files) {
        const fs::path path(f);
        const std::string ext = lower(path.extension().string());
        std::string name = lower(path.stem().string());
        if (ext != ".zip" && ext != ".7z") {  // name.part01.rar, or name.rar with name.r00
            size_t at = name.size();
            while (at && std::isdigit(static_cast<unsigned char>(name[at - 1]))) --at;
            if (ext == ".rar" && at < name.size() && at >= 5 && name.compare(at - 5, 5, ".part") == 0) name.resize(at - 5), name += ".part";
            name += ".rar";
        } else {
            name += ext;
        }
        std::vector<std::string>& set = sets[lower(path.parent_path().string()) + "/" + name];
        if (std::find(set.begin(), set.end(), f) == set.end()) set.push_back(f);
    }
    std::vector<std::vector<std::string>> out;
    for (auto& [name, set] : sets) {
        std::sort(set.begin(), set.end());
        out.push_back(std::move(set));
    }
    return out;
}

std::vector<std::string> archives_in(const std::string& dir, int depth) {
    std::vector<std::string> out;
    walk(dir, depth, [&](const fs::path& p, bool folder) {
        if (!folder && is_archive_name(p.string()) && lower(p.extension().string()) != ".7z") out.push_back(p.string());
        return true;
    });
    return out;
}

Dropped find_dropped(const std::string& documents) {
    Dropped out;
    std::error_code ec;
    const fs::path top(documents), games = top / "Games";
    std::uint64_t files = 0;
    std::string newest;
    const auto count = [&](const fs::path& p) {
        std::error_code e2;
        const std::uint64_t size = fs::file_size(p, e2);
        if (!e2) out.bytes += size;
        ++files;
        newest += p.filename().string() + "|" + std::to_string(size) + "\n";
    };
    for (const fs::path& place : {top, games})
        walk(place, 0, [&](const fs::path& p, bool folder) {
            if (!folder) {
                if (is_archive_name(p.string())) out.archives.push_back(p.string()), count(p);
                else if (is_game_file(p)) out.items.push_back(p.string()), count(p);
                return true;
            }
            if (place == games) {
                if (!fs::exists(p / ".via-import-incomplete", ec) && scan_game_folder(p.string(), 4).ready()) out.stored.push_back(p.string());
                return true;
            }
            if (p == games || p.filename() == "Inbox") return true;
            bool holds = false;
            walk(p, 4, [&](const fs::path& q, bool inner) {
                holds = !inner && (is_game_file(q) || is_archive_name(q.string()));
                return !holds;
            });
            if (!holds) return true;
            out.items.push_back(p.string());
            walk(p, 8, [&](const fs::path& q, bool inner) {
                if (!inner) count(q);
                return true;
            });
            return true;
        });
    if (out.any()) out.key = std::to_string(files) + "|" + std::to_string(out.bytes) + "|" + std::to_string(std::hash<std::string>{}(newest));
    return out;
}

Added add_files(const std::vector<std::string>& from, const std::string& into, const AddProgress& progress) {
    Added out;
    std::error_code ec;
    const fs::path root = fs::weakly_canonical(into, ec);
    std::vector<Copy> copies;
    for (const std::string& f : from) {
        const fs::path source = fs::weakly_canonical(f, ec);
        if (within(root, source)) return out.error = quoted(source) + " holds the game itself, so it cannot be added to it.", out;
        const std::string name = fs::is_directory(source, ec) ? source.filename().string() : right_name(source.filename().string());
        // The one file the game stops without that does not lie beside its .exe.
        const fs::path place = lower(name) == "ttdb_graphics.ttpf" ? fs::path("data/ttdb/graphics") / name : fs::path(name);
        if (!plan(source, place, &copies, &out.error)) return out;
    }
    if (copies.empty()) return out.error = "There are no files in it.", out;
    std::uint64_t all = 0, done = 0;
    for (const Copy& c : copies) all += c.bytes;

    std::vector<char> buffer(4u << 20);
    for (const Copy& c : copies) {
        if (progress && !progress(done, all, c.from.filename().string())) return out.cancelled = true, out;
        fs::path to = root;
        for (const fs::path& folder : c.to.parent_path()) {
            to = in_folder(to, folder.string());
            fs::create_directory(to, ec);
        }
        to = in_folder(to, c.to.filename().string());
        if (fs::is_directory(to, ec)) return out.error = "There is a folder called " + quoted(to) + " where this file belongs.", out;
        if (!fs::is_directory(to.parent_path(), ec)) return out.error = "The folder " + quoted(to.parent_path()) + " could not be made.", out;
        if (!fs::equivalent(c.from, to, ec) || ec) {
            fs::path part = to;
            part += kPart;
            fs::remove(part, ec);
            if (cloned(c.from, part)) done += c.bytes;
            else {
                const fs::space_info room = fs::space(root, ec);
                if (!ec && room.available < c.bytes + kReserve)
                    return out.error = "There is not enough free space for " + quoted(c.from) + ". What was added before it is there.", out;
                const File in(c.from, O_RDONLY), to_part(part, O_WRONLY | O_CREAT | O_TRUNC);
                bool stopped = false;
                ssize_t n = in.get() < 0 || to_part.get() < 0 ? -1 : 1;
                while (n > 0 && !stopped) {
                    n = ::read(in.get(), buffer.data(), buffer.size());
                    for (ssize_t at = 0, w = 0; at < n; at += w)
                        if ((w = ::write(to_part.get(), buffer.data() + at, static_cast<size_t>(n - at))) < 0) {
                            n = -1;
                            break;
                        }
                    if (n > 0) done += static_cast<std::uint64_t>(n);
                    stopped = progress && !progress(done, all, c.from.filename().string());
                }
                if (n < 0) out.error = reason(c.from);
                out.cancelled = stopped && n >= 0;
                if (!out.ok()) {
                    fs::remove(part, ec);
                    return out;
                }
            }
            fs::rename(part, to, ec);
            if (ec) return out.error = quoted(to) + " could not be put in its place: " + ec.message() + ".", out;
        } else {
            done += c.bytes;
        }
        ++out.files;
        out.bytes += c.bytes;
        out.places.push_back(to.lexically_relative(root).generic_string());
    }
    return out;
}

}  // namespace via::app
