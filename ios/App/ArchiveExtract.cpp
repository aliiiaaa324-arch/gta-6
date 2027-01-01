#include "ArchiveExtract.h"

#include <fcntl.h>
#include <locale.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>
#include <unordered_set>
#include <utility>

#include "AppName.h"
#include "LibArchiveApi.h"

namespace fs = std::filesystem;

namespace via::app {
namespace {

constexpr const char* kEncryptedText =
    "This archive is password-protected. Password-protected archives are not supported here: unpack it with a tool that "
    "asks for the password, then import the folder.";
constexpr const char* kTempName = ".via-part";

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string base_name(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string fmt_bytes(uint64_t b) {
    char buf[40];
    if (b >= (1ull << 30)) std::snprintf(buf, sizeof buf, "%.1f GiB", static_cast<double>(b) / double(1ull << 30));
    else if (b >= (1ull << 20)) std::snprintf(buf, sizeof buf, "%.1f MiB", static_cast<double>(b) / double(1ull << 20));
    else if (b >= (1ull << 10)) std::snprintf(buf, sizeof buf, "%.1f KiB", static_cast<double>(b) / double(1ull << 10));
    else std::snprintf(buf, sizeof buf, "%llu bytes", static_cast<unsigned long long>(b));
    return buf;
}

// Length of the well-formed UTF-8 sequence that starts at s[0] (n bytes available), or 0 when it is not well-formed.
size_t utf8_len(const unsigned char* s, size_t n) {
    if (n == 0) return 0;
    const unsigned c = s[0];
    if (c < 0x80) return 1;
    auto cont = [&](size_t i) { return i < n && (s[i] & 0xC0) == 0x80; };
    if (c >= 0xC2 && c <= 0xDF) return cont(1) ? 2 : 0;
    if (c >= 0xE0 && c <= 0xEF) {
        if (!cont(1) || !cont(2)) return 0;
        if (c == 0xE0 && s[1] < 0xA0) return 0;   // overlong
        if (c == 0xED && s[1] >= 0xA0) return 0;  // surrogate halves
        return 3;
    }
    if (c >= 0xF0 && c <= 0xF4) {
        if (!cont(1) || !cont(2) || !cont(3)) return 0;
        if (c == 0xF0 && s[1] < 0x90) return 0;   // overlong
        if (c == 0xF4 && s[1] >= 0x90) return 0;  // beyond U+10FFFF
        return 4;
    }
    return 0;
}

// Every byte that is not part of a well-formed sequence becomes '_' (APFS refuses names that are not UTF-8).
std::string scrub_utf8(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    const auto* p = reinterpret_cast<const unsigned char*>(in.data());
    for (size_t i = 0; i < in.size();) {
        const size_t n = utf8_len(p + i, in.size() - i);
        if (n == 0) {
            out.push_back('_');
            ++i;
        } else {
            out.append(in, i, n);
            i += n;
        }
    }
    return out;
}

// ---- volume names ----------------------------------------------------------------------------------------------------

struct VolName {
    std::string stem;  // lower case, without the part marker and extension
    long order = 0;
    bool part_style = false;  // name.part01.rar (else name.rar, name.r00, name.r01 ...)
};

bool all_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool parse_volume_name(const std::string& base, VolName* out) {
    const std::string lb = lower(base);
    if (ends_with(lb, ".rar")) {
        const std::string head = lb.substr(0, lb.size() - 4);
        const size_t p = head.rfind(".part");
        if (p != std::string::npos && all_digits(head.substr(p + 5)) && head.size() - (p + 5) <= 6) {
            out->stem = head.substr(0, p);
            out->order = std::stol(head.substr(p + 5));
            out->part_style = true;
            return true;
        }
        out->stem = head;
        out->order = 0;
        out->part_style = false;
        return true;
    }
    // name.r00 ... name.r99, name.s00 ... (RAR 3 and older numbering)
    if (lb.size() > 4 && lb[lb.size() - 4] == '.' && lb[lb.size() - 3] >= 'r' && lb[lb.size() - 3] <= 'z' &&
        std::isdigit(static_cast<unsigned char>(lb[lb.size() - 2])) && std::isdigit(static_cast<unsigned char>(lb[lb.size() - 1]))) {
        out->stem = lb.substr(0, lb.size() - 4);
        out->order = (lb[lb.size() - 3] - 'r') * 100 + 1 + std::stol(lb.substr(lb.size() - 2));
        out->part_style = false;
        return true;
    }
    return false;
}

std::string file_problem_name(const std::string& path) { return "\u201c" + base_name(path) + "\u201d"; }

// ---- the marker of a running unpack ----------------------------------------------------------------------------------
// A sentence for whoever opens the file, then one line per archive that is not completely unpacked into the folder: "archive", then the
// size and the name of each of its files, separated by tabs.

std::string marker_line(const std::vector<std::string>& volumes) {
    std::string line = "archive";
    for (const auto& v : volumes) {
        struct stat st;
        std::string name = base_name(v);
        for (char& c : name)
            if (static_cast<unsigned char>(c) < 0x20) c = '_';
        line += "\t" + std::to_string(::stat(v.c_str(), &st) == 0 ? static_cast<unsigned long long>(st.st_size) : 0ull) + "\t" + name;
    }
    return line;
}

bool read_marker(const std::string& dir, std::vector<std::string>* archives) {
    std::ifstream f(dir + "/" + kIncompleteMarker, std::ios::binary);
    if (!f) return false;
    for (std::string line; std::getline(f, line);)
        if (line.rfind("archive\t", 0) == 0) archives->push_back(line);
    return true;
}

// Replaced in one step, so that an app killed right here leaves the old marker or the new one. With no archive left the marker goes.
void write_marker(const std::string& dir, const std::vector<std::string>& archives) {
    const std::string marker = dir + "/" + kIncompleteMarker;
    if (archives.empty()) {
        ::unlink(marker.c_str());
        return;
    }
    std::string text = VIA_APP_NAME " was unpacking an archive into this folder and did not finish.\n";
    for (const auto& a : archives) text += a + "\n";
    const std::string tmp = dir + "/" + kTempName;
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return;
    const bool whole = ::write(fd, text.data(), text.size()) == static_cast<ssize_t>(text.size());
    if (::close(fd) != 0 || !whole || ::rename(tmp.c_str(), marker.c_str()) != 0) ::unlink(tmp.c_str());
}

bool names(const std::vector<std::string>& archives, const std::string& line) {
    return std::find(archives.begin(), archives.end(), line) != archives.end();
}

}  // namespace

// ---- public: kinds and sniffing --------------------------------------------------------------------------------------

const char* archive_kind_name(ArchiveKind kind) {
    switch (kind) {
        case ArchiveKind::Zip: return "ZIP";
        case ArchiveKind::Rar4: return "RAR";
        case ArchiveKind::Rar5: return "RAR 5";
        default: return "unknown";
    }
}

ArchiveKind sniff_archive_bytes(const unsigned char* d, size_t n) {
    static const unsigned char kRar4[7] = {'R', 'a', 'r', '!', 0x1A, 0x07, 0x00};
    static const unsigned char kRar5[8] = {'R', 'a', 'r', '!', 0x1A, 0x07, 0x01, 0x00};
    if (n >= 8 && std::memcmp(d, kRar5, 8) == 0) return ArchiveKind::Rar5;
    if (n >= 7 && std::memcmp(d, kRar4, 7) == 0) return ArchiveKind::Rar4;
    if (n >= 4 && d[0] == 'P' && d[1] == 'K' &&
        ((d[2] == 3 && d[3] == 4) || (d[2] == 5 && d[3] == 6) || (d[2] == 7 && d[3] == 8)))
        return ArchiveKind::Zip;
    return ArchiveKind::Unknown;
}

ArchiveKind sniff_archive_file(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return ArchiveKind::Unknown;
    unsigned char head[8] = {};
    ssize_t n;
    do { n = ::read(fd, head, sizeof head); } while (n < 0 && errno == EINTR);
    ::close(fd);
    return n > 0 ? sniff_archive_bytes(head, static_cast<size_t>(n)) : ArchiveKind::Unknown;
}

// ---- public: which files make up the archive -------------------------------------------------------------------------

VolumeSet order_archive_volumes(const std::vector<std::string>& picked) {
    VolumeSet set;
    std::vector<std::string> files;
    for (const auto& p : picked)
        if (!p.empty() && std::find(files.begin(), files.end(), p) == files.end()) files.push_back(p);
    if (files.empty()) {
        set.error = "No file was selected.";
        return set;
    }

    ArchiveKind kind = ArchiveKind::Unknown;
    for (const auto& f : files) {
        const ArchiveKind k = sniff_archive_file(f);
        if (k == ArchiveKind::Unknown) {
            struct stat st;
            if (::stat(f.c_str(), &st) != 0) set.error = "The file " + file_problem_name(f) + " cannot be read.";
            else if (lower(base_name(f)).find(".z0") != std::string::npos || ends_with(lower(f), ".7z") || ends_with(lower(f), ".tar") || ends_with(lower(f), ".gz"))
                set.error = file_problem_name(f) + " is not a ZIP or RAR file. Only ZIP and RAR are supported (not split ZIP parts, 7z or tar).";
            else
                set.error = file_problem_name(f) + " is not a ZIP or RAR file.";
            return set;
        }
        if (kind != ArchiveKind::Unknown && k != kind) {
            set.error = (kind == ArchiveKind::Zip || k == ArchiveKind::Zip)
                            ? "Select either one ZIP file or the parts of one RAR archive, not a mix of both."
                            : "These RAR files are of different versions (RAR and RAR 5), so they cannot be parts of one archive.";
            return set;
        }
        kind = k;
    }
    set.kind = kind;

    if (kind == ArchiveKind::Zip) {
        if (files.size() != 1) {
            set.error = "A ZIP file is one file: select just that one. Several ZIP files cannot be combined.";
            return set;
        }
        set.paths = files;
        return set;
    }

    if (files.size() == 1) {
        set.paths = files;
        return set;
    }

    // Several RAR files: they must be the parts of one archive, and none may be missing from the numbering.
    struct Part {
        std::string path;
        VolName name;
    };
    std::vector<Part> parts;
    for (const auto& f : files) {
        Part p;
        p.path = f;
        if (!parse_volume_name(base_name(f), &p.name)) {
            set.error = file_problem_name(f) + " does not look like a part of a multi-part RAR. Expected names like "
                        "name.part1.rar, name.part2.rar \u2026 or name.rar, name.r00, name.r01 \u2026";
            return set;
        }
        parts.push_back(std::move(p));
    }
    for (const auto& p : parts) {
        if (p.name.part_style != parts.front().name.part_style) {
            set.error = "These RAR files use two different part naming schemes, so they cannot be parts of one archive.";
            return set;
        }
        if (p.name.stem != parts.front().name.stem) {
            set.error = "These RAR files do not belong to the same archive (their names differ before the part number).";
            return set;
        }
    }
    std::stable_sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.name.order < b.name.order; });
    const bool part_style = parts.front().name.part_style;
    if (part_style) {
        if (parts.front().name.order > 1) {
            set.error = "Part " + std::to_string(parts.front().name.order > 1 ? 1 : 0) + " is missing. Select every part of the archive.";
            return set;
        }
    } else if (parts.front().name.order != 0) {
        set.error = "The first part (the .rar file) is missing. Select every part of the archive.";
        return set;
    }
    for (size_t i = 1; i < parts.size(); ++i) {
        const long want = parts.front().name.order + static_cast<long>(i);
        if (parts[i].name.order != want) {
            set.error = part_style ? "Part " + std::to_string(want) + " is missing. Select every part of the archive."
                                   : "A part is missing between " + file_problem_name(parts[i - 1].path) + " and " + file_problem_name(parts[i].path) +
                                         ". Select every part of the archive.";
            return set;
        }
    }
    for (const auto& p : parts) set.paths.push_back(p.path);
    return set;
}

std::string suggest_folder_name(const std::vector<std::string>& volumes) {
    std::string name = volumes.empty() ? std::string() : base_name(volumes.front());
    const std::string ln = lower(name);
    VolName vn;
    if (ends_with(ln, ".zip")) {
        name.resize(name.size() - 4);
    } else if (parse_volume_name(name, &vn)) {
        // cut the part marker and the extension off the original spelling: "Game.part01.rar" -> "Game". The stem is a prefix of
        // the lower-cased name; lower-casing keeps the byte length (only ASCII letters change), so it is a prefix of `name` too.
        name.resize(vn.stem.size());
    }
    std::string clean = scrub_utf8(name);
    std::string out;
    for (const char ch : clean) {
        const auto c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F || ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|') out.push_back('_');
        else out.push_back(ch);
    }
    // trim spaces and dots, then cut at 80 bytes on a character boundary
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    size_t start = 0;
    while (start < out.size() && (out[start] == ' ' || out[start] == '.')) ++start;
    out.erase(0, start);
    if (out.size() > 80) {
        size_t cut = 80;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;
        out.resize(cut);
        while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    }
    return out.empty() ? std::string("Game") : out;
}

// ---- public: entry names ---------------------------------------------------------------------------------------------

EntryPath sanitize_entry_path(const std::string& raw_name) {
    EntryPath r;
    std::string s = scrub_utf8(raw_name);
    for (char& c : s) {
        if (c == '\\') c = '/';
        else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = '_';
    }
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= s.size()) {
        const size_t j = s.find('/', i);
        std::string part = s.substr(i, j == std::string::npos ? std::string::npos : j - i);
        i = j == std::string::npos ? s.size() + 1 : j + 1;
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            r.verdict = EntryPath::Verdict::Unsafe;
            r.reason = "its path climbs out of the folder (..)";
            return r;
        }
        // "C:" in front of the path (a Windows absolute path): drop it like the leading slash
        if (parts.empty() && part.size() == 2 && std::isalpha(static_cast<unsigned char>(part[0])) && part[1] == ':') continue;
        if (part.size() > 255) {
            r.verdict = EntryPath::Verdict::Unsafe;
            r.reason = "a name in its path is longer than 255 bytes";
            return r;
        }
        parts.push_back(std::move(part));
    }
    if (parts.empty()) return r;  // Nothing: "./", "/" and the like
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k) r.rel.push_back('/');
        r.rel += parts[k];
    }
    r.verdict = EntryPath::Verdict::Ok;
    return r;
}

// ---- public: an unpack that did not finish ---------------------------------------------------------------------------

std::vector<UnfinishedUnpack> find_unfinished_unpacks(const std::string& games_root) {
    std::vector<UnfinishedUnpack> out;
    std::error_code ec;
    for (fs::directory_iterator it(games_root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_symlink(e2) || !it->is_directory(e2)) continue;
        std::vector<std::string> archives;
        UnfinishedUnpack u;
        u.dir = it->path().string();
        if (!read_marker(u.dir, &archives)) continue;
        if (!archives.empty()) {  // archive <size> <name> ...
            const size_t name = archives.front().find('\t', sizeof "archive");
            if (name != std::string::npos) u.archive = archives.front().substr(name + 1, archives.front().find('\t', name + 1) - name - 1);
        }
        out.push_back(std::move(u));
    }
    std::sort(out.begin(), out.end(), [](const UnfinishedUnpack& a, const UnfinishedUnpack& b) { return a.dir < b.dir; });
    return out;
}

std::string unfinished_unpack_of(const std::string& games_root, const std::vector<std::string>& volumes) {
    const std::string line = marker_line(volumes);
    for (const auto& u : find_unfinished_unpacks(games_root)) {
        std::vector<std::string> archives;
        if (read_marker(u.dir, &archives) && names(archives, line)) return u.dir;
    }
    return {};
}

// ---- the reader ------------------------------------------------------------------------------------------------------
namespace {

struct Reader {
    const la::Api* api = nullptr;
    archive* a = nullptr;
    ~Reader() {
        if (a) {
            api->read_close(a);
            api->read_free(a);
        }
    }
    Reader() = default;
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
};

// libarchive's message in the user's terms: encryption and unsupported methods get their own sentence.
std::string describe_error(const la::Api& api, archive* a, const std::string& what) {
    const char* raw = a ? api.error_string(a) : nullptr;
    const std::string msg = raw ? raw : "";
    const std::string lm = lower(msg);
    if (lm.find("encrypt") != std::string::npos || lm.find("password") != std::string::npos || lm.find("passphrase") != std::string::npos)
        return kEncryptedText;
    // A RAR whose next header is all zeros, or data that ends too early.
    for (const char* cut : {"too small block", "truncated", "unexpected end", "premature end"})
        if (lm.find(cut) != std::string::npos)
            return "The archive is not whole: it ends too early, or a part of it is empty or missing. A download or copy that was interrupted looks like that. Get the whole archive and try again.";
    std::string out = what;
    if (!msg.empty()) out += " (" + msg + ")";
    if (lm.find("multi-disk") != std::string::npos || lm.find("multi disk") != std::string::npos || lm.find("disk") != std::string::npos)
        out += " Multi-part ZIP files are not supported; a multi-part RAR is.";
    return out;
}

bool open_reader(const la::Api& api, ArchiveKind kind, const std::vector<std::string>& volumes, Reader* out, std::string* err) {
    out->api = &api;
    out->a = api.read_new();
    if (!out->a) {
        *err = "The archive reader could not be started (out of memory).";
        return false;
    }
    int r = la::kFailed;
    switch (kind) {
        case ArchiveKind::Zip: r = api.read_support_format_zip(out->a); break;
        case ArchiveKind::Rar4: r = api.read_support_format_rar(out->a); break;
        case ArchiveKind::Rar5:
            if (!api.read_support_format_rar5) {
                *err = "This iOS version's archive library cannot read RAR 5 files. Re-pack the archive as RAR 4 or ZIP.";
                return false;
            }
            r = api.read_support_format_rar5(out->a);
            break;
        default: break;
    }
    if (r != la::kOk) {
        *err = describe_error(api, out->a, std::string("This iOS version cannot read ") + archive_kind_name(kind) + " files.");
        return false;
    }
    std::vector<const char*> names;
    names.reserve(volumes.size() + 1);
    for (const auto& v : volumes) names.push_back(v.c_str());
    names.push_back(nullptr);
    r = api.read_open_filenames(out->a, names.data(), 1u << 20);
    if (r != la::kOk) {
        *err = describe_error(api, out->a, "The archive file could not be opened.");
        return false;
    }
    return true;
}

// A UTF-8 locale for the calling thread while it is alive (see ArchiveOptions::try_utf8_locale). uselocale() only changes the
// calling thread, so nothing else in the app sees it, and the destructor puts the previous locale back.
class Utf8Locale {
public:
    explicit Utf8Locale(bool want) {
        if (!want) return;
        for (const char* name : {"en_US.UTF-8", "C.UTF-8", "UTF-8"}) {
            loc_ = newlocale(LC_CTYPE_MASK, name, static_cast<locale_t>(nullptr));
            if (loc_) break;
        }
        if (loc_) prev_ = uselocale(loc_);
    }
    ~Utf8Locale() {
        if (loc_) {
            uselocale(prev_);
            freelocale(loc_);
        }
    }
    Utf8Locale(const Utf8Locale&) = delete;
    Utf8Locale& operator=(const Utf8Locale&) = delete;
    bool active() const { return loc_ != nullptr; }

private:
    locale_t loc_ = static_cast<locale_t>(nullptr);
    locale_t prev_ = static_cast<locale_t>(nullptr);
};

constexpr const char* kNameProblemText =
    "A file name in this archive uses characters (for example Arabic, Chinese or accented letters) that this iOS version's archive "
    "library cannot read here. Nothing was written. Use plain English letters in the file names, or unpack the archive with another "
    "tool and import the folder.";

enum class Next { Entry, End, Error };

// One header. libarchive answers "warning" when it cannot turn a name into the thread's character set and then hands over an entry
// WITHOUT a name; unpacking on would silently drop that file, so every warning is an error here (a name that cannot be read gets
// its own sentence).
Next next_entry(const la::Api& api, archive* a, archive_entry** e, std::string* err) {
    const int r = api.read_next_header(a, e);
    if (r == la::kEof) return Next::End;
    if (r == la::kOk) return Next::Entry;
    const char* raw = api.error_string(a);
    const std::string lm = lower(raw ? raw : "");
    if (r == la::kWarn && (lm.find("cannot be converted") != std::string::npos || lm.find("can't be converted") != std::string::npos))
        *err = kNameProblemText;
    else
        *err = describe_error(api, a, "The archive could not be read all the way through.");
    return Next::Error;
}

struct Entry {
    enum class Kind { File, Dir, Skip };
    Kind kind = Kind::Skip;
    std::string rel;
    uint64_t size = 0;
    bool size_known = false;
    bool encrypted = false;
    bool unsafe = false;
    std::string why;  // unsafe: reason; skip: "link", "special"
    std::string shown;  // the name as the archive spells it (for messages)
};

Entry classify(const la::Api& api, archive_entry* e) {
    Entry en;
    const char* raw = api.entry_pathname_utf8 ? api.entry_pathname_utf8(e) : nullptr;
    if (!raw) raw = api.entry_pathname(e);
    en.shown = raw ? raw : "";
    // The hard-link target is asked in UTF-8 first: the plain getter converts to the thread's locale and returns nothing for a target
    // with non-ASCII letters, which would turn a link into an empty regular file.
    const char* hard = api.entry_hardlink_utf8 ? api.entry_hardlink_utf8(e) : nullptr;
    if (!hard || !*hard) hard = api.entry_hardlink(e);
    const unsigned ft = static_cast<unsigned>(api.entry_filetype(e)) & la::kIfMt;
    if ((hard && *hard) || ft == la::kIfLnk) {
        en.kind = Entry::Kind::Skip;
        en.why = "link";
        return en;
    }
    if (ft != la::kIfReg && ft != la::kIfDir && ft != 0) {
        en.kind = Entry::Kind::Skip;
        en.why = "special";
        return en;
    }
    if (!raw || !*raw) {  // a file or folder with no name: libarchive could not read it; never skip it silently
        en.unsafe = true;
        en.why = "the archive gives it no readable name";
        return en;
    }
    const EntryPath p = sanitize_entry_path(en.shown);
    if (p.verdict == EntryPath::Verdict::Unsafe) {
        en.unsafe = true;
        en.why = p.reason;
        return en;
    }
    if (p.verdict == EntryPath::Verdict::Nothing) {
        en.kind = Entry::Kind::Skip;
        en.why = "empty";
        return en;
    }
    // names the unpacker itself uses
    const std::string& rel = p.rel;
    const size_t slash = rel.rfind('/');
    const std::string last = slash == std::string::npos ? rel : rel.substr(slash + 1);
    if (rel == kIncompleteMarker || last == kTempName) {
        en.kind = Entry::Kind::Skip;
        en.why = "reserved";
        return en;
    }
    en.rel = rel;
    en.kind = ft == la::kIfDir ? Entry::Kind::Dir : Entry::Kind::File;
    if (en.kind == Entry::Kind::File) {
        en.encrypted = api.entry_is_encrypted(e) != 0;
        const int64_t sz = api.entry_size_is_set(e) ? api.entry_size(e) : -1;
        if (sz >= 0) {
            en.size = static_cast<uint64_t>(sz);
            en.size_known = true;
        }
    }
    return en;
}

// Whether an earlier unpack of the same archive finished this file: only a complete file ever gets its final name.
bool already_unpacked(const std::string& root, const Entry& en) {
    struct stat st;
    return en.size_known && en.size >= kKeepFromBytes && ::lstat((root + "/" + en.rel).c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
           static_cast<uint64_t>(st.st_size) == en.size;
}

size_t depth_of(const std::string& rel) { return static_cast<size_t>(std::count(rel.begin(), rel.end(), '/')); }

std::string parent_of(const std::string& rel) {
    const size_t slash = rel.rfind('/');
    return slash == std::string::npos ? std::string() : rel.substr(0, slash);
}

void add_skip_notes(ArchiveScan* s, uint64_t links, uint64_t specials) {
    if (links) s->notes.push_back(std::to_string(links) + (links == 1 ? " link" : " links") + " in the archive will not be created");
    if (specials) s->notes.push_back(std::to_string(specials) + (specials == 1 ? " special file" : " special files") + " will not be created");
}

}  // namespace

// ---- public: scan ----------------------------------------------------------------------------------------------------

ArchiveScan scan_archive(const std::vector<std::string>& volumes, const ArchiveOptions& opt, const ProgressFn& progress) {
    ArchiveScan s;
    std::string why;
    const la::Api* api = la::load(&why);
    if (!api) {
        s.error = why;
        return s;
    }
    if (volumes.empty()) {
        s.error = "No archive file was given.";
        return s;
    }
    s.kind = sniff_archive_file(volumes.front());
    if (s.kind == ArchiveKind::Unknown) {
        s.error = file_problem_name(volumes.front()) + " is not a ZIP or RAR file.";
        return s;
    }
    const Utf8Locale utf8(opt.try_utf8_locale);  // before the reader exists: it fixes its character set on first use
    Reader rd;
    if (!open_reader(*api, s.kind, volumes, &rd, &s.error)) return s;

    std::vector<std::string> unfinished;
    const bool resume = !opt.resume_dir.empty() && read_marker(opt.resume_dir, &unfinished) && names(unfinished, marker_line(volumes));
    std::unordered_set<std::string> big_names;
    size_t best_depth = static_cast<size_t>(-1);
    uint64_t links = 0, specials = 0;
    std::vector<std::string> inside;  // what the error says when this is no game: the first names, an archive in it, a sealed package
    std::string inner_archive, sealed;
    for (;;) {
        archive_entry* e = nullptr;
        const Next nx = next_entry(*api, rd.a, &e, &s.error);
        if (nx == Next::End) break;
        if (nx == Next::Error) return s;
        if (++s.entries > opt.max_entries) {
            s.error = "This archive has more than " + std::to_string(opt.max_entries) + " entries, which is more than this app unpacks.";
            return s;
        }
        const Entry en = classify(*api, e);
        if (en.unsafe) {
            s.error = "The archive was refused because \u201c" + en.shown + "\u201d is not a safe name: " + en.why + ". Nothing was written.";
            return s;
        }
        switch (en.kind) {
            case Entry::Kind::Dir: ++s.dirs; break;
            case Entry::Kind::Skip:
                ++s.skipped;
                if (en.why == "link") ++links;
                else if (en.why == "special") ++specials;
                break;
            case Entry::Kind::File: {
                if (en.encrypted) {
                    s.error = kEncryptedText;
                    return s;
                }
                ++s.files;
                s.unpacked_bytes += en.size;
                if (en.size >= kKeepFromBytes && !big_names.insert(lower(en.rel)).second) s.repeated_names = true;
                if (resume && already_unpacked(opt.resume_dir, en)) {
                    ++s.kept_files;
                    s.kept_bytes += en.size;
                }
                const size_t slash = en.rel.rfind('/');
                const std::string last = lower(slash == std::string::npos ? en.rel : en.rel.substr(slash + 1));
                if (inside.size() < 3) inside.push_back(base_name(en.rel));
                if (inner_archive.empty() && (ends_with(last, ".zip") || ends_with(last, ".rar") || ends_with(last, ".7z"))) inner_archive = base_name(en.rel);
                if (ends_with(last, ".zip") || ends_with(last, ".rar")) s.has_archives = true;
                if (sealed.empty() && (ends_with(last, ".xvc") || ends_with(last, ".msixvc") || ends_with(last, ".xvs"))) sealed = base_name(en.rel);
                if (ends_with(last, ".rpf") || ends_with(last, ".exe")) s.has_game_files = true;
                if (last == "shaders.rpf") {
                    const size_t d = depth_of(en.rel);
                    if (!s.has_shaders_rpf || d < best_depth) {
                        s.has_shaders_rpf = true;
                        best_depth = d;
                        s.package_dir = parent_of(en.rel);
                    }
                }
                break;
            }
        }
        if (progress && (s.entries % 256) == 0) {
            Progress p;
            p.phase = Progress::Phase::Checking;
            p.files_done = s.entries;
            if (!progress(p)) {
                s.cancelled = true;
                s.error = "Cancelled.";
                return s;
            }
        }
    }
    add_skip_notes(&s, links, specials);
    if (s.repeated_names) s.kept_files = s.kept_bytes = 0;

    if (opt.require_shaders_rpf && !s.has_shaders_rpf) {
        s.not_a_game = true;
        s.error = "It is not the whole game: there is no shaders.rpf in it. ";
        if (!sealed.empty()) s.error += "\u201c" + sealed + "\u201d in it is a sealed Xbox package, which this app cannot open.";
        else if (!inner_archive.empty()) s.error += "\u201c" + inner_archive + "\u201d in it is an archive too: unpack this one in the Files app and choose that one here.";
        else if (inside.empty()) s.error += "It is empty.";
        else {
            s.error += "It holds " + std::string(s.files == 1 ? "one file" : std::to_string(s.files) + " files") + ": ";
            for (size_t i = 0; i < inside.size(); ++i) s.error += (i ? ", " : "") + inside[i];
            s.error += s.files > inside.size() ? " and so on." : ".";
        }
        return s;
    }
    if (opt.free_bytes && s.needed_bytes() + opt.reserve_bytes > opt.free_bytes) {
        const uint64_t need = s.needed_bytes() + opt.reserve_bytes;
        s.error = "Not enough free space. The archive unpacks to " + fmt_bytes(s.unpacked_bytes) +
                  (s.kept_bytes ? " (" + fmt_bytes(s.kept_bytes) + " of it is there already)" : std::string()) + " and the phone has " +
                  fmt_bytes(opt.free_bytes) + " free; about " + fmt_bytes(need - opt.free_bytes) +
                  " more is needed (a small reserve is kept). A folder needs no second copy: one that is unpacked already, on the phone or on a "
                  "USB-C drive, can be chosen with \u201cThe whole game folder\u201d.";
        return s;
    }
    s.ok = true;
    return s;
}

// ---- public: unpack --------------------------------------------------------------------------------------------------
namespace {

// Makes real folders under `root`, one level at a time, refusing anything that is already there but is not a folder.
class DirMaker {
public:
    explicit DirMaker(std::string root) : root_(std::move(root)) { made_.insert(std::string()); }
    bool make(const std::string& rel, std::string* err) {
        if (made_.count(rel)) return true;
        if (!make(parent_of(rel), err)) return false;
        const std::string full = root_ + "/" + rel;
        if (::mkdir(full.c_str(), 0755) != 0) {
            struct stat st;
            if (errno != EEXIST) {
                *err = errno == ENOSPC ? "The phone ran out of storage space while unpacking." : "The folder \u201c" + rel + "\u201d could not be created (" + std::strerror(errno) + ").";
                return false;
            }
            if (::lstat(full.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
                *err = "\u201c" + rel + "\u201d is a folder in the archive, but a file or link of that name already exists.";
                return false;
            }
        }
        made_.insert(rel);
        return true;
    }

private:
    std::string root_;
    std::unordered_set<std::string> made_;
};

struct Counters {
    uint64_t files_done = 0;
    uint64_t bytes_done = 0;
};

enum class Write { Ok, Failed, Cancelled };

// The file's data goes to the disk before its new name does.
bool flush_before_rename(int fd) {
#if defined(__APPLE__)
    if (::fcntl(fd, F_BARRIERFSYNC) == 0) return true;  // not every file system has it
#endif
    return ::fsync(fd) == 0;
}

Write write_file(const la::Api& api, archive* a, DirMaker& dirs, const std::string& root, const Entry& en, const ArchiveScan& scan,
                 Counters* counters, uint64_t* since_report, const ProgressFn& progress, std::string* err) {
    const std::string parent = parent_of(en.rel);
    if (!dirs.make(parent, err)) return Write::Failed;
    const std::string dir_full = parent.empty() ? root : root + "/" + parent;
    const std::string tmp = dir_full + "/" + kTempName;
    const std::string fin = root + "/" + en.rel;
    if (fin.size() >= 1000) {
        *err = "The path \u201c" + en.rel + "\u201d is too long for the file system.";
        return Write::Failed;
    }
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) {
        *err = errno == ENOSPC ? "The phone ran out of storage space while unpacking."
                               : "The file \u201c" + en.rel + "\u201d could not be created (" + std::strerror(errno) + ").";
        return Write::Failed;
    }
    auto fail = [&](const std::string& text) {
        ::close(fd);
        ::unlink(tmp.c_str());
        *err = text;
        return Write::Failed;
    };

    uint64_t pos = 0;
    for (;;) {
        const void* buf = nullptr;
        size_t n = 0;
        int64_t off = 0;
        const int r = api.read_data_block(a, &buf, &n, &off);
        if (r == la::kEof) break;
        if (r != la::kOk) {
            return fail(describe_error(api, a, "\u201c" + en.rel + "\u201d could not be unpacked. The archive may be damaged, password-protected (not supported here), "
                                                   "or a part of a multi-part RAR may be missing."));
        }
        if (off < 0 || static_cast<uint64_t>(off) != pos) return fail("\u201c" + en.rel + "\u201d has an unexpected layout inside the archive.");
        const auto* p = static_cast<const unsigned char*>(buf);
        size_t left = n;
        while (left) {
            const ssize_t w = ::write(fd, p, left);
            if (w < 0) {
                if (errno == EINTR) continue;
                return fail(errno == ENOSPC ? "The phone ran out of storage space while unpacking \u201c" + en.rel + "\u201d."
                                            : "Writing \u201c" + en.rel + "\u201d failed (" + std::strerror(errno) + ").");
            }
            p += w;
            left -= static_cast<size_t>(w);
        }
        pos += n;
        counters->bytes_done += n;
        *since_report += n;
        if (progress && *since_report >= (1u << 20)) {
            *since_report = 0;
            Progress pr;
            pr.phase = Progress::Phase::Writing;
            pr.files_done = counters->files_done;
            pr.files_total = scan.files;
            pr.bytes_done = counters->bytes_done;
            pr.bytes_total = scan.unpacked_bytes;
            pr.current = &en.rel;
            if (!progress(pr)) {
                ::close(fd);
                ::unlink(tmp.c_str());
                return Write::Cancelled;
            }
        }
    }
    if (en.size_known && pos != en.size) {
        return fail("\u201c" + en.rel + "\u201d came out " + fmt_bytes(pos) + " but the archive says " + fmt_bytes(en.size) +
                    ". If this is a multi-part RAR, one or more parts are missing; otherwise the archive is damaged.");
    }
    if (pos >= kKeepFromBytes && !flush_before_rename(fd))
        return fail(errno == ENOSPC ? "The phone ran out of storage space while unpacking." : "Writing \u201c" + en.rel + "\u201d failed (" + std::strerror(errno) + ").");
    if (::close(fd) != 0) {
        ::unlink(tmp.c_str());
        *err = errno == ENOSPC ? "The phone ran out of storage space while unpacking." : "Writing \u201c" + en.rel + "\u201d failed (" + std::strerror(errno) + ").";
        return Write::Failed;
    }
    if (::rename(tmp.c_str(), fin.c_str()) != 0) {
        const int e = errno;
        ::unlink(tmp.c_str());
        *err = "The file \u201c" + en.rel + "\u201d could not be put in place (" + std::strerror(e) + ").";
        return Write::Failed;
    }
    return Write::Ok;
}

}  // namespace

ExtractResult extract_archive(const std::vector<std::string>& volumes, const std::string& dest, const ArchiveOptions& opt,
                              const ArchiveScan* prescan, const ProgressFn& progress) {
    ExtractResult res;
    std::string why;
    const la::Api* api = la::load(&why);
    if (!api) {
        res.error = why;
        return res;
    }
    ArchiveScan own;
    const ArchiveScan* scan = prescan;
    if (!scan || !scan->ok) {
        own = scan_archive(volumes, opt, progress);
        if (!own.ok) {
            res.error = own.error;
            res.cancelled = own.cancelled;
            return res;
        }
        scan = &own;
    }
    res.package_dir = scan->package_dir;
    res.skipped = scan->skipped;

    // the destination
    std::error_code ec;
    const bool existed = fs::exists(dest, ec);
    fs::create_directories(dest, ec);
    if (ec || !fs::is_directory(dest, ec)) {
        res.error = "The folder for the game could not be created (" + (ec ? ec.message() : std::string("not a folder")) + ").";
        return res;
    }
    const std::string mine = marker_line(volumes);
    std::vector<std::string> unfinished;
    read_marker(dest, &unfinished);
    const bool was_unfinished = names(unfinished, mine);
    const bool resume = was_unfinished && !scan->repeated_names;
    if (!was_unfinished) unfinished.push_back(mine);
    write_marker(dest, unfinished);
    auto abandon = [&]() {
        std::error_code e2;
        if (!existed) fs::remove_all(dest, e2);  // a folder this call made: nothing of it is worth keeping
    };

    const Utf8Locale utf8(opt.try_utf8_locale);
    Reader rd;
    std::string err;
    if (!open_reader(*api, scan->kind, volumes, &rd, &err)) {
        res.error = err;
        abandon();
        return res;
    }

    DirMaker dirs(dest);
    Counters counters;
    uint64_t since_report = 0, bytes_kept = 0;
    for (;;) {
        archive_entry* e = nullptr;
        const Next nx = next_entry(*api, rd.a, &e, &err);
        if (nx == Next::End) break;
        if (nx == Next::Error) {
            res.error = err;
            abandon();
            return res;
        }
        const Entry en = classify(*api, e);
        if (en.unsafe) {  // cannot happen after a scan of the same file, but the file may have changed in between
            res.error = "The archive was refused because \u201c" + en.shown + "\u201d is not a safe name: " + en.why + ".";
            abandon();
            return res;
        }
        if (en.kind == Entry::Kind::Skip) continue;
        if (en.kind == Entry::Kind::Dir) {
            if (!dirs.make(en.rel, &err)) {
                res.error = err;
                abandon();
                return res;
            }
            continue;
        }
        if (en.encrypted) {
            res.error = kEncryptedText;
            abandon();
            return res;
        }
        if (progress) {
            Progress pr;
            pr.phase = Progress::Phase::Writing;
            pr.files_done = counters.files_done;
            pr.files_total = scan->files;
            pr.bytes_done = counters.bytes_done;
            pr.bytes_total = scan->unpacked_bytes;
            pr.current = &en.rel;
            if (!progress(pr)) {
                res.cancelled = true;
                res.error = "Cancelled.";
                abandon();
                return res;
            }
        }
        if (resume && already_unpacked(dest, en)) {
            ++res.files_kept;
            bytes_kept += en.size;
            ++counters.files_done;
            counters.bytes_done += en.size;
            continue;
        }
        const Write w = write_file(*api, rd.a, dirs, dest, en, *scan, &counters, &since_report, progress, &err);
        if (w == Write::Cancelled) {
            res.cancelled = true;
            res.error = "Cancelled.";
            abandon();
            return res;
        }
        if (w == Write::Failed) {
            res.error = err;
            abandon();
            return res;
        }
        ++counters.files_done;
    }
    unfinished.erase(std::find(unfinished.begin(), unfinished.end(), mine));
    write_marker(dest, unfinished);
    res.ok = true;
    res.files_written = counters.files_done - res.files_kept;
    res.bytes_written = counters.bytes_done - bytes_kept;
    if (progress) {
        Progress pr;
        pr.phase = Progress::Phase::Writing;
        pr.files_done = counters.files_done;
        pr.files_total = scan->files;
        pr.bytes_done = counters.bytes_done;
        pr.bytes_total = scan->unpacked_bytes;
        progress(pr);
    }
    return res;
}

bool archive_utf8_locale_available() {
    const Utf8Locale probe(true);
    return probe.active();
}

bool archive_library_ready(std::string* detail) {
    std::string why;
    const la::Api* api = la::load(&why);
    if (!api) {
        if (detail) *detail = why;
        return false;
    }
    if (detail) {
        const char* v = api->version_string();
        *detail = v ? v : "libarchive";
        if (!api->read_support_format_rar5) *detail += " (no RAR 5)";
    }
    return true;
}

}  // namespace via::app
