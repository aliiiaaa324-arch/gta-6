// Tests of the ZIP / RAR import core (ios/App/ArchiveExtract.cpp) against the real system libarchive.
//
//   archive_extract_test FIXTURE_DIR      (FIXTURE_DIR is written by tools/ios/make_archive_fixtures.py)
//
// The RAR archives are libarchive's own test archives (RAR 4 and RAR 5, multi-part, solid, encrypted, with links and unicode
// names); the ZIP archives are made by Python's zipfile, including the name layouts an unpacker must survive. Expected contents
// are re-computed here (same generators as the Python script, libarchive's published CRC32 values for the solid set), never
// read back from the archive under test. Everything is unpacked into a fresh temporary folder that is removed at the end.

#include "ArchiveExtract.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <locale.h>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace via::app;
namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failed = 0;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        ++g_checks;                                                                    \
        if (!(cond)) {                                                                 \
            ++g_failed;                                                                \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)

#define CHECK_MSG(cond, msg)                                                                         \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failed;                                                                              \
            std::printf("FAIL %s:%d  %s  [%s]\n", __FILE__, __LINE__, #cond, std::string(msg).c_str()); \
        }                                                                                            \
    } while (0)

static bool contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// ---- fixtures and scratch folders ------------------------------------------------------------------------------------
static std::string g_fx;
static std::string g_tmp;
static int g_counter = 0;

static std::string zipf(const char* n) { return g_fx + "/zip/" + n; }
static std::string rarf(const char* n) { return g_fx + "/rar/" + n; }
static std::string new_dest(const char* tag) { return g_tmp + "/" + tag + "_" + std::to_string(++g_counter); }

static bool exists(const std::string& p) {
    struct stat st;
    return ::lstat(p.c_str(), &st) == 0;
}

static std::string slurp(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static void spit(const std::string& p, const std::string& data) {
    std::ofstream f(p, std::ios::binary);
    f << data;
}

// every entry below `root`, relative, "/" after folders, "@" after links; sorted
static std::vector<std::string> tree(const std::string& root) {
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::exists(root, ec)) return out;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::none, ec), end; !ec && it != end; it.increment(ec)) {
        std::string rel = fs::relative(it->path(), root, ec).string();
        if (it->is_symlink(ec)) rel += "@";
        else if (it->is_directory(ec)) rel += "/";
        out.push_back(rel);
    }
    std::sort(out.begin(), out.end());
    return out;
}

static std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + v[i];
    return s;
}

static void check_tree(int line, const std::string& dest, std::vector<std::string> want) {
    std::sort(want.begin(), want.end());
    const auto got = tree(dest);
    ++g_checks;
    if (got != want) {
        ++g_failed;
        std::printf("FAIL line %d: folder holds [%s], expected [%s]\n", line, join(got).c_str(), join(want).c_str());
    }
}
#define CHECK_TREE(dest, ...) check_tree(__LINE__, dest, std::vector<std::string> __VA_ARGS__)

// ---- expected data -----------------------------------------------------------------------------------------------------
// Same generator as blob() in tools/ios/make_archive_fixtures.py.
static std::string blob(size_t n, uint32_t seed) {
    std::string out;
    uint32_t x = seed;
    while (out.size() < n) {
        x = x * 1664525u + 1013904223u;
        const char b[4] = {static_cast<char>(x & 0xFF), static_cast<char>((x >> 8) & 0xFF), static_cast<char>((x >> 16) & 0xFF),
                           static_cast<char>((x >> 24) & 0xFF)};
        out.append(b, 4);
    }
    out.resize(n);
    return out;
}

static std::string repeat(const std::string& s, int times) {
    std::string out;
    out.reserve(s.size() * static_cast<size_t>(times));
    for (int i = 0; i < times; ++i) out += s;
    return out;
}

// libarchive's test data generator (test_read_format_rar5.c, verify_data): 32-bit words k*k - 3k + (1 + magic), floored at 0
static std::string pattern(int size, int magic) {
    std::string s(static_cast<size_t>(size), '\0');
    for (int i = 0; i < size / 4; ++i) {
        const int k = i + 1;
        int val = k * k - 3 * k + (1 + magic);
        if (val < 0) val = 0;
        std::memcpy(&s[static_cast<size_t>(i) * 4], &val, 4);
    }
    return s;
}

static uint32_t crc32_of(const std::string& s) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        made = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (const unsigned char b : s) c = table[(c ^ b) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static std::string g_shaders, g_exe, g_big;
static const std::string kReadme = "readme text\r\nsecond line\r\n";

// ---- running an unpack -----------------------------------------------------------------------------------------------
struct Run {
    ArchiveScan scan;
    ExtractResult res;
    std::string dest;
};

static Run unpack(const std::vector<std::string>& vols, const char* tag, const ArchiveOptions& opt = {}, const ProgressFn& pf = {}) {
    Run r;
    r.dest = new_dest(tag);
    r.scan = scan_archive(vols, opt, pf);
    r.res = extract_archive(vols, r.dest, opt, r.scan.ok ? &r.scan : nullptr, pf);
    return r;
}

static ArchiveOptions loose() {  // no shaders.rpf required (the RAR test archives are not game packages)
    ArchiveOptions o;
    o.require_shaders_rpf = false;
    return o;
}

static void expect_refused(const Run& r, const char* part, const char* what) {
    CHECK_MSG(!r.res.ok, what);
    CHECK_MSG(contains(r.res.error, part), std::string(what) + ": error was \"" + r.res.error + "\"");
    CHECK_MSG(!exists(r.dest), std::string(what) + ": the folder must not exist afterwards");
}

// ---- tests -----------------------------------------------------------------------------------------------------------

static void test_sniff() {
    const unsigned char zip1[] = {'P', 'K', 3, 4, 0, 0, 0, 0};
    const unsigned char zip2[] = {'P', 'K', 5, 6};
    const unsigned char zip3[] = {'P', 'K', 7, 8};
    const unsigned char zipbad[] = {'P', 'K', 1, 2};
    const unsigned char rar4[] = {'R', 'a', 'r', '!', 0x1A, 7, 0, 0xCF};
    const unsigned char rar5[] = {'R', 'a', 'r', '!', 0x1A, 7, 1, 0};
    const unsigned char rar5cut[] = {'R', 'a', 'r', '!', 0x1A, 7, 1};  // 7 bytes: RAR 5 needs 8
    const unsigned char rar_short[] = {'R', 'a', 'r', '!', 0x1A, 7};
    CHECK(sniff_archive_bytes(zip1, sizeof zip1) == ArchiveKind::Zip);
    CHECK(sniff_archive_bytes(zip2, sizeof zip2) == ArchiveKind::Zip);
    CHECK(sniff_archive_bytes(zip3, sizeof zip3) == ArchiveKind::Zip);
    CHECK(sniff_archive_bytes(zipbad, sizeof zipbad) == ArchiveKind::Unknown);
    CHECK(sniff_archive_bytes(rar4, sizeof rar4) == ArchiveKind::Rar4);
    CHECK(sniff_archive_bytes(rar5, sizeof rar5) == ArchiveKind::Rar5);
    CHECK(sniff_archive_bytes(rar5cut, sizeof rar5cut) == ArchiveKind::Unknown);
    CHECK(sniff_archive_bytes(rar_short, sizeof rar_short) == ArchiveKind::Unknown);
    CHECK(sniff_archive_bytes(nullptr, 0) == ArchiveKind::Unknown);
    CHECK(sniff_archive_bytes(zip1, 3) == ArchiveKind::Unknown);

    CHECK(sniff_archive_file(zipf("basic_deflate.zip")) == ArchiveKind::Zip);
    CHECK(sniff_archive_file(zipf("empty.zip")) == ArchiveKind::Zip);
    CHECK(sniff_archive_file(rarf("test_read_format_rar.rar")) == ArchiveKind::Rar4);
    CHECK(sniff_archive_file(rarf("test_read_format_rar5_stored.rar")) == ArchiveKind::Rar5);
    CHECK(sniff_archive_file(zipf("really_rar.zip")) == ArchiveKind::Rar5);  // the content decides, not the name
    CHECK(sniff_archive_file(zipf("not_a_zip.zip")) == ArchiveKind::Unknown);
    CHECK(sniff_archive_file(g_tmp + "/does-not-exist.zip") == ArchiveKind::Unknown);
    CHECK(std::string(archive_kind_name(ArchiveKind::Zip)) == "ZIP");
    CHECK(std::string(archive_kind_name(ArchiveKind::Rar5)) == "RAR 5");
}

static void test_sanitize() {
    struct Row {
        const char* in;
        EntryPath::Verdict v;
        const char* rel;
    };
    using V = EntryPath::Verdict;
    const std::string long255(255, 'a'), long256(256, 'a');
    const Row rows[] = {
        {"Game/shaders.rpf", V::Ok, "Game/shaders.rpf"},
        {"/abs/x", V::Ok, "abs/x"},
        {"///abs//x", V::Ok, "abs/x"},
        {"C:\\Win\\g.exe", V::Ok, "Win/g.exe"},
        {"c:/x", V::Ok, "x"},
        {"1:/y", V::Ok, "1:/y"},
        {"ab:/y", V::Ok, "ab:/y"},
        {"\\\\srv\\share\\f", V::Ok, "srv/share/f"},
        {"./a/./b//c/", V::Ok, "a/b/c"},
        {"a/b/", V::Ok, "a/b"},
        {"..hidden", V::Ok, "..hidden"},
        {"a..b", V::Ok, "a..b"},
        {"...", V::Ok, "..."},
        {"a/b/../c", V::Unsafe, ""},
        {"..", V::Unsafe, ""},
        {"../x", V::Unsafe, ""},
        {"a\\..\\x", V::Unsafe, ""},
        {"/../x", V::Unsafe, ""},
        {"x/..", V::Unsafe, ""},
        {"", V::Nothing, ""},
        {"/", V::Nothing, ""},
        {"./", V::Nothing, ""},
        {".", V::Nothing, ""},
        {"C:", V::Nothing, ""},
        {"a\x01" "b/c", V::Ok, "a_b/c"},
        {"bad\xFF.txt", V::Ok, "bad_.txt"},
        {"bad\xC0\xAF.txt", V::Ok, "bad__.txt"},     // overlong "/" is not a slash and not UTF-8
        {"sur\xED\xA0\x80.txt", V::Ok, "sur___.txt"},  // an encoded surrogate half
        {"\xD9\x85\xD9\x84\xD9\x81.txt", V::Ok, "\xD9\x85\xD9\x84\xD9\x81.txt"},
        {"\xF0\x9F\x91\x8B.txt", V::Ok, "\xF0\x9F\x91\x8B.txt"},
    };
    for (const Row& r : rows) {
        const EntryPath p = sanitize_entry_path(r.in);
        CHECK_MSG(p.verdict == r.v, std::string("verdict for \"") + r.in + "\"");
        if (r.v == V::Ok) CHECK_MSG(p.rel == r.rel, std::string("path for \"") + r.in + "\" was \"" + p.rel + "\"");
        if (r.v == V::Unsafe) CHECK_MSG(!p.reason.empty(), std::string("reason for \"") + r.in + "\"");
    }
    CHECK(sanitize_entry_path(long255).verdict == V::Ok);
    CHECK(sanitize_entry_path(long256).verdict == V::Unsafe);
    CHECK(sanitize_entry_path("x/" + long256).verdict == V::Unsafe);
}

static void test_folder_names() {
    CHECK(suggest_folder_name({"/x/Game.part01.rar"}) == "Game");
    CHECK(suggest_folder_name({"/x/Game.PART02.RAR"}) == "Game");
    CHECK(suggest_folder_name({"/x/a.part1.rar"}) == "a");  // the stem "a" also occurs inside ".part1.rar"
    CHECK(suggest_folder_name({"/x/My Game.rar"}) == "My Game");
    CHECK(suggest_folder_name({"/x/Game.zip"}) == "Game");
    CHECK(suggest_folder_name({"/x/Game.ZIP"}) == "Game");
    CHECK(suggest_folder_name({"/x/a:b*c?.zip"}) == "a_b_c_");
    CHECK(suggest_folder_name({"/x/  spaced .zip"}) == "spaced");
    CHECK(suggest_folder_name({"/x/...zip"}) == "Game");
    CHECK(suggest_folder_name({}) == "Game");
    CHECK(suggest_folder_name({"/x/Game.rar", "/x/Game.r00"}) == "Game");
    const std::string longname(200, 'x');
    CHECK(suggest_folder_name({"/x/" + longname + ".zip"}).size() == 80);
    std::string arabic;
    for (int i = 0; i < 100; ++i) arabic += "\xD9\x84";  // 100 x U+0644 = 200 bytes
    const std::string cut = suggest_folder_name({"/x/" + arabic + ".zip"});
    CHECK(cut.size() == 80);  // cut between characters: an even number of bytes
    CHECK(cut.find('\0') == std::string::npos);
}

static std::string make_part_files(const char* names[], size_t n, const std::string& model) {
    const std::string dir = new_dest("parts");
    fs::create_directories(dir);
    const std::string bytes = slurp(model);
    for (size_t i = 0; i < n; ++i) spit(dir + "/" + names[i], bytes);
    return dir;
}

static void test_volume_order() {
    CHECK(!order_archive_volumes({}).error.empty());
    CHECK(!order_archive_volumes({g_tmp + "/nope.rar"}).error.empty());
    CHECK(contains(order_archive_volumes({g_tmp + "/nope.rar"}).error, "cannot be read"));
    CHECK(contains(order_archive_volumes({zipf("not_a_zip.zip")}).error, "not a ZIP or RAR"));

    // one file is always fine
    VolumeSet one = order_archive_volumes({zipf("basic_deflate.zip"), zipf("basic_deflate.zip")});
    CHECK(one.error.empty() && one.kind == ArchiveKind::Zip && one.paths.size() == 1);  // duplicates collapse
    CHECK(order_archive_volumes({rarf("test_read_format_rar.rar")}).kind == ArchiveKind::Rar4);
    CHECK(order_archive_volumes({rarf("test_read_format_rar5_stored.rar")}).kind == ArchiveKind::Rar5);

    // two ZIPs, a ZIP and a RAR, RAR 4 with RAR 5
    CHECK(contains(order_archive_volumes({zipf("basic_deflate.zip"), zipf("empty.zip")}).error, "one file"));
    CHECK(contains(order_archive_volumes({zipf("basic_deflate.zip"), rarf("test_read_format_rar.rar")}).error, "not a mix"));
    CHECK(contains(order_archive_volumes({rarf("test_read_format_rar.rar"), rarf("test_read_format_rar5_stored.rar")}).error, "different versions"));

    // the real multi-part sets, given in the wrong order
    VolumeSet mv = order_archive_volumes({rarf("test_rar_multivolume_single_file.part3.rar"), rarf("test_rar_multivolume_single_file.part1.rar"),
                                          rarf("test_rar_multivolume_single_file.part2.rar")});
    CHECK_MSG(mv.error.empty(), mv.error);
    CHECK(mv.kind == ArchiveKind::Rar4 && mv.paths.size() == 3);
    if (mv.paths.size() == 3) {
        CHECK(contains(mv.paths[0], "part1.rar") && contains(mv.paths[1], "part2.rar") && contains(mv.paths[2], "part3.rar"));
    }
    VolumeSet gap = order_archive_volumes({rarf("test_rar_multivolume_single_file.part1.rar"), rarf("test_rar_multivolume_single_file.part3.rar")});
    CHECK(contains(gap.error, "Part 2 is missing"));
    VolumeSet nofirst = order_archive_volumes({rarf("test_rar_multivolume_single_file.part2.rar"), rarf("test_rar_multivolume_single_file.part3.rar")});
    CHECK(contains(nofirst.error, "Part 1 is missing"));

    // numbers sort as numbers (part2 before part10), whatever the name padding
    const char* many[] = {"g.part1.rar", "g.part2.rar", "g.part3.rar", "g.part4.rar", "g.part5.rar", "g.part6.rar",
                          "g.part7.rar", "g.part8.rar", "g.part9.rar", "g.part10.rar", "g.part11.rar"};
    const std::string md = make_part_files(many, 11, rarf("test_read_format_rar.rar"));
    std::vector<std::string> shuffled;
    for (int i : {10, 2, 0, 9, 4, 7, 1, 8, 3, 6, 5}) shuffled.push_back(md + "/" + many[i]);
    VolumeSet ordered = order_archive_volumes(shuffled);
    CHECK_MSG(ordered.error.empty(), ordered.error);
    bool in_order = ordered.paths.size() == 11;
    for (size_t i = 0; in_order && i < 11; ++i) in_order = ordered.paths[i] == md + "/" + many[i];
    CHECK(in_order);
    // ... and zero-padded names
    const char* padded[] = {"h.part01.rar", "h.part02.rar", "h.part10.rar"};
    const std::string pd = make_part_files(padded, 3, rarf("test_read_format_rar.rar"));
    CHECK(contains(order_archive_volumes({pd + "/h.part10.rar", pd + "/h.part01.rar", pd + "/h.part02.rar"}).error, "Part 3 is missing"));

    // older numbering: name.rar, name.r00, name.r01 ...
    const char* old[] = {"o.rar", "o.r00", "o.r01", "o.r02"};
    const std::string od = make_part_files(old, 4, rarf("test_read_format_rar.rar"));
    VolumeSet ov = order_archive_volumes({od + "/o.r02", od + "/o.r00", od + "/o.rar", od + "/o.r01"});
    CHECK_MSG(ov.error.empty(), ov.error);
    bool old_ok = ov.paths.size() == 4;
    for (size_t i = 0; old_ok && i < 4; ++i) old_ok = ov.paths[i] == od + "/" + old[i];
    CHECK(old_ok);
    CHECK(contains(order_archive_volumes({od + "/o.r00", od + "/o.r01"}).error, "first part"));
    CHECK(contains(order_archive_volumes({od + "/o.rar", od + "/o.r01"}).error, "missing"));

    // parts of different archives, mixed naming, names that are not part names
    const char* other[] = {"a.part1.rar", "b.part2.rar", "weird.bin", "weird2.bin", "c.rar", "c.part2.rar"};
    const std::string xd = make_part_files(other, 6, rarf("test_read_format_rar.rar"));
    CHECK(contains(order_archive_volumes({xd + "/a.part1.rar", xd + "/b.part2.rar"}).error, "do not belong"));
    CHECK(contains(order_archive_volumes({xd + "/weird.bin", xd + "/weird2.bin"}).error, "does not look like"));
    CHECK(contains(order_archive_volumes({xd + "/c.rar", xd + "/c.part2.rar"}).error, "two different"));
}

static void test_library() {
    std::string detail;
    const bool ready = archive_library_ready(&detail);
    CHECK_MSG(ready, detail);
    CHECK(detail.find("libarchive") != std::string::npos);
    std::printf("   system library: %s\n", detail.c_str());
}

static void check_package_tree(const std::string& dest, int line_tag) {
    (void)line_tag;
    CHECK_TREE(dest, ({"Game/", "Game/Data/", "Game/Data/data.bin", "Game/empty/", "Game/game.exe", "Game/shaders.rpf", "Game/sub/", "Game/sub/dir/",
                       "Game/sub/dir/readme.txt"}));
    CHECK(slurp(dest + "/Game/shaders.rpf") == g_shaders);
    CHECK(slurp(dest + "/Game/game.exe") == g_exe);
    CHECK(slurp(dest + "/Game/sub/dir/readme.txt") == kReadme);
    CHECK(slurp(dest + "/Game/Data/data.bin") == g_big);
}

static void test_zip_package(const char* name, bool must_work) {
    const std::vector<std::string> vols = {zipf(name)};
    if (!must_work && !exists(zipf(name))) {  // this Python could not write that method
        std::printf("   %-20s skipped (fixture not generated)\n", name);
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const Run r = unpack(vols, "pkg");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("   %-20s %s  (%.0f ms, %s)\n", name, r.res.ok ? "unpacked" : "refused ", ms, r.res.ok ? "ok" : r.res.error.c_str());
    if (!r.res.ok) {
        // A compression method this system library lacks has to end as a clean refusal, never as a half-written folder.
        CHECK_MSG(!must_work, std::string(name) + " must unpack: " + r.res.error);
        CHECK(!exists(r.dest));
        CHECK(!r.res.error.empty());
        return;
    }
    CHECK(r.scan.ok && r.scan.kind == ArchiveKind::Zip);
    CHECK(r.scan.files == 4 && r.scan.dirs == 2 && r.scan.skipped == 0);
    CHECK(r.scan.unpacked_bytes == g_shaders.size() + g_exe.size() + kReadme.size() + g_big.size());
    CHECK(r.scan.has_shaders_rpf && r.scan.package_dir == "Game");
    CHECK(r.res.files_written == 4 && r.res.bytes_written == r.scan.unpacked_bytes && r.res.package_dir == "Game");
    check_package_tree(r.dest, 0);
    struct stat st;
    CHECK(::stat((r.dest + "/Game/shaders.rpf").c_str(), &st) == 0 && (st.st_mode & 0777) == 0644);
    CHECK(::stat((r.dest + "/Game/sub").c_str(), &st) == 0 && (st.st_mode & 0777) == 0755);
}

static void test_progress_and_cancel() {
    const std::vector<std::string> vols = {zipf("basic_deflate.zip")};
    const ArchiveOptions opt;
    ArchiveScan pre = scan_archive(vols, opt);
    CHECK_MSG(pre.ok, pre.error);

    // with a prescan the unpack reports only the writing phase, monotonic, ending at the declared total
    std::vector<Progress> calls;
    std::vector<std::string> names;
    auto record = [&](const Progress& p) {
        calls.push_back(p);
        names.push_back(p.current ? *p.current : std::string());
        calls.back().current = nullptr;
        return true;
    };
    const std::string dest = new_dest("progress");
    const ExtractResult res = extract_archive(vols, dest, opt, &pre, record);
    CHECK_MSG(res.ok, res.error);
    CHECK(calls.size() >= 8);  // 4 file starts, the 3 MiB file reports about every MiB, and the final call
    bool mono = true, only_writing = true;
    for (size_t i = 0; i < calls.size(); ++i) {
        only_writing = only_writing && calls[i].phase == Progress::Phase::Writing;
        if (i) mono = mono && calls[i].bytes_done >= calls[i - 1].bytes_done && calls[i].files_done >= calls[i - 1].files_done;
        mono = mono && calls[i].bytes_total == pre.unpacked_bytes && calls[i].files_total == 4;
    }
    CHECK(mono && only_writing);
    CHECK(!calls.empty() && calls.back().bytes_done == pre.unpacked_bytes && calls.back().files_done == 4);
    CHECK(std::find(names.begin(), names.end(), "Game/Data/data.bin") != names.end());

    // without a prescan the first pass reports "Checking" calls (600 entries -> two calls) before any writing
    std::vector<Progress::Phase> phases;
    auto phases_only = [&](const Progress& p) {
        phases.push_back(p.phase);
        return true;
    };
    const Run many = unpack({zipf("many.zip")}, "many", ArchiveOptions{}, phases_only);
    CHECK_MSG(many.res.ok, many.res.error);
    CHECK(many.scan.files == 601 && many.scan.entries == 601);
    const size_t checking = std::count(phases.begin(), phases.end(), Progress::Phase::Checking);
    CHECK_MSG(checking == 2, std::to_string(checking));  // entries 256 and 512; the unpack had a prescan, so it did not look again
    {
        // no prescan: extract_archive looks first (two more "Checking" calls), then writes
        phases.clear();
        const std::string d2 = new_dest("noprescan");
        const ExtractResult r2 = extract_archive({zipf("many.zip")}, d2, ArchiveOptions{}, nullptr, phases_only);
        CHECK_MSG(r2.ok, r2.error);
        CHECK(std::count(phases.begin(), phases.end(), Progress::Phase::Checking) == 2);
        CHECK(!phases.empty() && phases.front() == Progress::Phase::Checking && phases.back() == Progress::Phase::Writing);
    }

    // cancel while writing the second file: nothing is left of a new folder
    int starts = 0;
    auto cancel_second = [&](const Progress& p) {
        if (p.phase == Progress::Phase::Writing && p.current) ++starts;
        return !(p.phase == Progress::Phase::Writing && p.files_done >= 1);
    };
    starts = 0;
    const std::string cdest = new_dest("cancel");
    const ExtractResult cres = extract_archive(vols, cdest, opt, &pre, cancel_second);
    CHECK(!cres.ok && cres.cancelled);
    CHECK(!exists(cdest));
    CHECK(starts >= 2);

    // cancel inside the first pass (after 256 entries)
    auto cancel_scan = [&](const Progress& p) { return p.phase != Progress::Phase::Checking; };
    const ArchiveScan cscan = scan_archive({zipf("many.zip")}, opt, cancel_scan);
    CHECK(!cscan.ok && cscan.cancelled);

    // cancel into a folder that already exists: it stays, the marker says "unfinished", no temporary file is left,
    // and what was there before is untouched
    const std::string keep = new_dest("keep");
    fs::create_directories(keep);
    spit(keep + "/keep.txt", "mine");
    const ExtractResult kres = extract_archive(vols, keep, opt, &pre, cancel_second);
    CHECK(!kres.ok && kres.cancelled);
    CHECK(exists(keep + "/keep.txt") && slurp(keep + "/keep.txt") == "mine");
    CHECK(exists(keep + "/" + kIncompleteMarker));
    for (const auto& e : tree(keep)) CHECK_MSG(e.find(".via-part") == std::string::npos, e);
}

static void test_zip_names() {
    // climbs out of the folder: the whole archive is refused, before anything is written
    for (const char* n : {"slip.zip", "slip_deep.zip", "slip_backslash.zip"}) {
        const Run r = unpack({zipf(n)}, "slip");
        expect_refused(r, "not a safe name", n);
        CHECK(!exists(g_tmp + "/evil.txt") && !exists(g_tmp + "/evil2.txt") && !exists(g_tmp + "/evil3.txt"));
        CHECK(!r.scan.ok);
    }
    // absolute names are put inside the folder
    {
        const Run r = unpack({zipf("absolute.zip")}, "abs");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"abs/", "abs/shaders.rpf", "Win/", "Win/game.exe", "server/", "server/share/", "server/share/x.txt"}));
        CHECK(r.res.package_dir == "abs");
        CHECK(!exists("/abs"));
    }
    {
        const Run r = unpack({zipf("backslash.zip")}, "bs");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf", "Game/sub/", "Game/sub/file.txt"}));
        CHECK(slurp(r.dest + "/Game/sub/file.txt") == kReadme);
    }
    {
        const Run r = unpack({zipf("dots.zip")}, "dots");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf", "Game/double/", "Game/double/slash.txt", "Game/..hidden", "Game/a..b"}));
    }
    // links are skipped and counted; names the unpacker itself uses are skipped too
    {
        const Run r = unpack({zipf("symlink.zip")}, "sym");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf"}));
        CHECK(r.scan.skipped == 2 && r.res.skipped == 2);
        CHECK(!r.scan.notes.empty() && contains(r.scan.notes[0], "2 links"));
    }
    {
        const Run r = unpack({zipf("reserved.zip")}, "res");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf"}));
        CHECK(r.scan.skipped == 2 && r.scan.files == 1);
    }
    // a file where a folder is needed
    {
        const Run r = unpack({zipf("clash.zip")}, "clash");
        expect_refused(r, "already exists", "clash.zip");
    }
    // the later entry of two with the same name wins
    {
        const Run r = unpack({zipf("dup.zip")}, "dup");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf"}));
        CHECK(slurp(r.dest + "/Game/shaders.rpf") == "second one");
        CHECK(r.scan.files == 2);
    }
    // shaders.rpf is found in any letter case, at any depth; the shallowest one is the package
    {
        const Run r = unpack({zipf("casing.zip")}, "case");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.scan.has_shaders_rpf && r.scan.package_dir == "Game");
        CHECK_TREE(r.dest, ({"Game/", "Game/SHADERS.RPF", "Game/Game.EXE"}));
    }
    {
        const Run r = unpack({zipf("nested.zip")}, "nested");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.res.package_dir == "Releases/2026/Build");
    }
    {
        const Run r = unpack({zipf("two_packages.zip")}, "two");
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.res.package_dir == "top");
    }
    // Unicode names. The test process runs in the "C" locale like the app does; libarchive can only hand over the name of a
    // UTF-8 entry when the thread has a UTF-8 locale, which the unpacker switches to when the system has one.
    {
        const std::string arabic = "\xD9\x85\xD9\x84\xD9\x81.txt";
        const std::string japan = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";
        const std::string file = "\xE3\x83\x95" "\xE3\x82\xA1" "\xE3\x82\xA4" "\xE3\x83\xAB" ".txt";
        const bool have = archive_utf8_locale_available();
        std::printf("   UTF-8 locale available for the unpacking thread: %s\n", have ? "yes" : "no");
        const Run r = unpack({zipf("unicode.zip")}, "uni");
        if (have) {
            CHECK_MSG(r.res.ok, r.res.error);
            CHECK_TREE(r.dest, ({"Game/", "Game/shaders.rpf", "Game/" + arabic, "Game/" + japan + "/", "Game/" + japan + "/" + file}));
            CHECK(slurp(r.dest + "/Game/" + arabic) == kReadme);
        } else {
            expect_refused(r, "cannot read here", "unicode.zip without a UTF-8 locale");
        }
        // A system without any UTF-8 locale (switched off here). Either the names cannot be read and the archive is refused
        // clearly, nothing written, no entry silently dropped (glibc: libarchive converts through the locale), or this
        // system's libarchive hands the names over without a locale (macOS's does) and then every one must be exactly right.
        // What must never happen is an unpack that is ok with a name missing or mangled.
        ArchiveOptions off;
        off.try_utf8_locale = false;
        const Run uni_off = unpack({zipf("unicode.zip")}, "uni_off", off);
        if (uni_off.res.ok) {
            std::printf("   unicode.zip with the switch off: unpacked without a locale (this libarchive converts the names itself)\n");
            CHECK_TREE(uni_off.dest,
                       ({"Game/", "Game/shaders.rpf", "Game/" + arabic, "Game/" + japan + "/", "Game/" + japan + "/" + file}));
            CHECK(slurp(uni_off.dest + "/Game/" + arabic) == kReadme);
        } else {
            expect_refused(uni_off, "cannot read here", "unicode.zip with the switch off");
        }
        // plain ASCII names do not need the locale
        const Run plain = unpack({zipf("basic_deflate.zip")}, "ascii_off", off);
        CHECK_MSG(plain.res.ok, plain.res.error);
        // the thread's locale is the one it had before
        CHECK(std::string(setlocale(LC_CTYPE, nullptr)) == "C");
    }
}

static void test_zip_requirements() {
    // no shaders.rpf: refused for a new game, accepted when adding to one
    {
        const Run r = unpack({zipf("noshaders.zip")}, "nosh");
        expect_refused(r, "shaders.rpf", "noshaders.zip");
        CHECK(r.scan.not_a_game && r.scan.has_game_files && !r.scan.has_archives);
        CHECK_MSG(contains(r.scan.error, "It holds 2 files: ") && contains(r.scan.error, "game.exe") && contains(r.scan.error, "readme.txt."), r.scan.error);
    }
    {
        const Run r = unpack({zipf("archive_in_archive.zip")}, "archive_in_archive");
        CHECK(r.scan.not_a_game && !r.scan.has_game_files && r.scan.has_archives);
        CHECK_MSG(contains(r.scan.error, "Part.RAR") && contains(r.scan.error, "is an archive too"), r.scan.error);
        const Run r2 = unpack({zipf("sealed.zip")}, "sealed");
        CHECK(r2.scan.not_a_game);
        CHECK_MSG(contains(r2.scan.error, "title.xvc") && contains(r2.scan.error, "sealed Xbox package"), r2.scan.error);
    }
    {
        const Run r = unpack({zipf("noshaders.zip")}, "nosh2", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(!r.scan.has_shaders_rpf && r.scan.files == 2);
        CHECK_TREE(r.dest, ({"Game/", "Game/game.exe", "Game/readme.txt"}));
    }
    {
        const Run r = unpack({zipf("empty.zip")}, "empty");
        expect_refused(r, "shaders.rpf", "empty.zip");
        const Run r2 = unpack({zipf("empty.zip")}, "empty2", loose());
        CHECK_MSG(r2.res.ok, r2.res.error);
        CHECK(r2.scan.entries == 0 && r2.res.files_written == 0);
        CHECK_TREE(r2.dest, ({}));
    }
    // free space: the numbers are in the message, nothing is created
    {
        ArchiveOptions o;
        o.free_bytes = 1 << 20;
        o.reserve_bytes = 0;
        const Run r = unpack({zipf("basic_deflate.zip")}, "space", o);
        expect_refused(r, "Not enough free space", "free space");
        CHECK(r.scan.unpacked_bytes == g_shaders.size() + g_exe.size() + kReadme.size() + g_big.size());  // the UI can still show the size
        ArchiveOptions edge;
        edge.free_bytes = r.scan.unpacked_bytes + (1 << 20);
        edge.reserve_bytes = 1 << 20;  // exactly enough
        const Run ok = unpack({zipf("basic_deflate.zip")}, "space2", edge);
        CHECK_MSG(ok.res.ok, ok.res.error);
        edge.free_bytes -= 1;  // one byte short
        const Run bad = unpack({zipf("basic_deflate.zip")}, "space3", edge);
        expect_refused(bad, "Not enough free space", "one byte short");
    }
    // too many entries
    {
        ArchiveOptions o;
        o.max_entries = 100;
        const Run r = unpack({zipf("many.zip")}, "cap", o);
        expect_refused(r, "more than 100 entries", "many.zip");
    }
}

static void test_bad_archives() {
    expect_refused(unpack({zipf("encrypted.zip")}, "enc"), "password-protected", "encrypted.zip");
    expect_refused(unpack({rarf("test_read_format_rar4_encrypted.rar")}, "enc4", loose()), "password-protected", "RAR 4 encrypted");
    expect_refused(unpack({rarf("test_read_format_rar5_encrypted.rar")}, "enc5", loose()), "password-protected", "RAR 5 encrypted");
    expect_refused(unpack({zipf("not_a_zip.zip")}, "nz"), "not a ZIP or RAR", "not_a_zip.zip");
    {  // a flipped byte in stored data: the CRC catches it, and the half-written file is not left behind
        const Run r = unpack({zipf("badcrc.zip")}, "crc");
        CHECK(!r.res.ok);
        CHECK(!r.res.error.empty());
        CHECK(!exists(r.dest));
    }
    {  // cut off: no half-unpacked folder either
        const Run r = unpack({zipf("truncated.zip")}, "cut");
        CHECK(!r.res.ok);
        CHECK(!r.res.error.empty());
        CHECK(!exists(r.dest));
    }
    {  // a RAR of which only the first bytes arrived: zeros where the rest should be
        spit(g_tmp + "/zeros.rar", std::string("Rar!\x1A\x07\x01\x00", 8) + std::string(1 << 16, '\0'));
        expect_refused(unpack({g_tmp + "/zeros.rar"}, "zeros", loose()), "The archive is not whole", "a RAR of zeros");
    }
    {  // a missing archive
        const Run r = unpack({g_tmp + "/nothing.zip"}, "nothing");
        CHECK(!r.res.ok && !exists(r.dest));
    }
}

static void test_merge_into_existing() {
    // adding to an existing game folder: what is there stays, same-named files are replaced, the marker is gone at the end
    const std::string dest = new_dest("merge");
    fs::create_directories(dest + "/Game");
    spit(dest + "/keep.txt", "mine");
    spit(dest + "/Game/shaders.rpf", "old");
    ArchiveOptions o = loose();
    const ArchiveScan scan = scan_archive({zipf("basic_deflate.zip")}, o);
    CHECK_MSG(scan.ok, scan.error);
    const ExtractResult res = extract_archive({zipf("basic_deflate.zip")}, dest, o, &scan);
    CHECK_MSG(res.ok, res.error);
    CHECK(slurp(dest + "/keep.txt") == "mine");
    CHECK(slurp(dest + "/Game/shaders.rpf") == g_shaders);
    CHECK(!exists(dest + "/" + kIncompleteMarker));
    CHECK(exists(dest + "/Game/Data/data.bin"));

    // a link standing where a folder is needed: nothing is written through it
    const std::string outside = new_dest("outside");
    fs::create_directories(outside);
    const std::string guarded = new_dest("guarded");
    fs::create_directories(guarded);
    CHECK(::symlink(outside.c_str(), (guarded + "/Game").c_str()) == 0);
    const ExtractResult bad = extract_archive({zipf("basic_deflate.zip")}, guarded, o);
    CHECK(!bad.ok);
    CHECK(contains(bad.error, "already exists"));
    CHECK(tree(outside).empty());
    CHECK(exists(guarded));  // it existed before: it stays
    CHECK(exists(guarded + "/" + kIncompleteMarker));
}

// ---- an unpack the app did not live to finish ---------------------------------------------------------------------------

static uint64_t inode(const std::string& p) {
    struct stat st;
    return ::lstat(p.c_str(), &st) == 0 ? static_cast<uint64_t>(st.st_ino) : 0;
}

// What an app that is killed while it writes file number `after` + 1 leaves behind: the files before it, the marker, and a half-written
// temporary file. (A cancelled unpack into a folder that was there before leaves the first two.)
static std::string killed_unpack(const std::string& games, const char* folder, const std::string& zip, uint64_t after, const char* half_in) {
    const std::string dest = games + "/" + folder;
    fs::create_directories(dest);
    const ExtractResult r = extract_archive({zip}, dest, ArchiveOptions{}, nullptr,
                                            [&](const Progress& p) { return !(p.phase == Progress::Phase::Writing && p.files_done >= after); });
    CHECK(!r.ok && r.cancelled);
    fs::create_directories(dest + "/" + half_in);
    spit(dest + "/" + half_in + "/.via-part", "half");
    return dest;
}

static void test_resume() {
    const std::string zip = zipf("resume.zip"), other = zipf("basic_deflate.zip");
    const std::string shaders = repeat(blob(1024, 11), 9 << 10), a = repeat(blob(1024, 12), 8 << 10), small = repeat(blob(1024, 13), 100),
                      b = repeat(blob(1024, 14), 12 << 10);
    const uint64_t total = shaders.size() + g_exe.size() + a.size() + small.size() + b.size();
    const auto check_whole = [&](const std::string& dest) {
        CHECK_TREE(dest, ({"Game/", "Game/Data/", "Game/Data/a.bin", "Game/Data/b.bin", "Game/Data/small.bin", "Game/game.exe", "Game/shaders.rpf"}));
        CHECK(slurp(dest + "/Game/shaders.rpf") == shaders && slurp(dest + "/Game/game.exe") == g_exe);
        CHECK(slurp(dest + "/Game/Data/a.bin") == a && slurp(dest + "/Game/Data/small.bin") == small && slurp(dest + "/Game/Data/b.bin") == b);
    };
    const std::string games = new_dest("games");
    fs::create_directories(games);
    CHECK(find_unfinished_unpacks(games).empty() && find_unfinished_unpacks(games + "/nothing").empty());

    // Killed in the third file: the folder is found by the archive's files, and only by them.
    const std::string dest = killed_unpack(games, "Game", zip, 2, "Game/Data");
    fs::create_directories(games + "/Finished");
    spit(games + "/readme.txt", "a file, not a folder");
    std::vector<UnfinishedUnpack> left = find_unfinished_unpacks(games);
    CHECK(left.size() == 1 && left[0].dir == dest && left[0].archive == "resume.zip");
    CHECK(unfinished_unpack_of(games, {zip}) == dest && unfinished_unpack_of(games, {other}).empty());
    {
        const std::string moved = new_dest("moved");  // the same archive in another place is still the same; one of another size is not
        fs::create_directories(moved);
        fs::copy_file(zip, moved + "/resume.zip");
        CHECK(unfinished_unpack_of(games, {moved + "/resume.zip"}) == dest);
        std::ofstream(moved + "/resume.zip", std::ios::app | std::ios::binary) << "x";
        CHECK(unfinished_unpack_of(games, {moved + "/resume.zip"}).empty());
    }

    // What is there already needs no space: the check counts the rest only, and says so when even that does not fit.
    ArchiveOptions o;
    o.resume_dir = dest;
    o.reserve_bytes = 0;
    o.free_bytes = total - shaders.size();
    ArchiveScan scan = scan_archive({zip}, o);
    CHECK_MSG(scan.ok, scan.error);
    CHECK(scan.unpacked_bytes == total && scan.kept_files == 1 && scan.kept_bytes == shaders.size() && scan.needed_bytes() == o.free_bytes);
    --o.free_bytes;
    const ArchiveScan tight = scan_archive({zip}, o);
    CHECK(!tight.ok && contains(tight.error, "Not enough free space") && contains(tight.error, "there already") && contains(tight.error, "The whole game folder"));
    ArchiveOptions fresh = o;
    fresh.resume_dir.clear();
    fresh.free_bytes = total - 1;
    const ArchiveScan full = scan_archive({zip}, fresh);
    CHECK(!full.ok && full.kept_files == 0 && !contains(full.error, "there already"));

    // The second run keeps the big file (the same inode), writes the small one again, ends at the declared total and leaves no marker.
    const uint64_t shaders_inode = inode(dest + "/Game/shaders.rpf");
    spit(dest + "/Game/game.exe", std::string(g_exe.size(), 'x'));  // a small file is never trusted
    Progress last;
    bool mono = true;
    const ExtractResult res = extract_archive({zip}, dest, o, &scan, [&](const Progress& p) {
        mono = mono && p.bytes_done >= last.bytes_done && p.files_done >= last.files_done;
        last = p;
        return true;
    });
    CHECK_MSG(res.ok, res.error);
    CHECK(res.files_kept == 1 && res.files_written == 4 && res.bytes_written == total - shaders.size());
    CHECK(mono && last.files_done == 5 && last.bytes_done == total);
    CHECK(inode(dest + "/Game/shaders.rpf") == shaders_inode);
    check_whole(dest);
    CHECK(find_unfinished_unpacks(games).empty());

    // A finished folder is no unfinished one: the same archive unpacked over it writes everything.
    const ExtractResult again = extract_archive({zip}, dest, ArchiveOptions{});
    CHECK(again.ok && again.files_kept == 0 && again.files_written == 5 && inode(dest + "/Game/shaders.rpf") != shaders_inode);

    // A big file of another size is not the archive's: written again.
    const std::string odd = killed_unpack(games, "Odd", zip, 4, "Game/Data");
    spit(odd + "/Game/Data/a.bin", a + "x");
    const ExtractResult fixed = extract_archive({zip}, odd, ArchiveOptions{});
    CHECK_MSG(fixed.ok, fixed.error);
    CHECK(fixed.files_kept == 1);
    check_whole(odd);

    // Another archive added to an unfinished folder does not make it finished: the first one is still named, and can still go on.
    const std::string both = killed_unpack(games, "Both", zip, 3, "Game/Data");
    const ExtractResult added = extract_archive({rarf("test_read_format_rar5_stored.rar")}, both, loose());
    CHECK_MSG(added.ok, added.error);
    CHECK(added.files_kept == 0 && slurp(both + "/helloworld.txt") == "hello libarchive test suite!\n");
    CHECK(unfinished_unpack_of(games, {zip}) == both);
    const ExtractResult rest = extract_archive({zip}, both, ArchiveOptions{});
    CHECK(rest.ok && rest.files_kept == 2 && !exists(both + "/" + kIncompleteMarker));

    // A big file that is in the archive twice (the second one counts): which one the folder holds cannot be told, so nothing is kept.
    const std::string dup = killed_unpack(games, "Dup", zipf("resume_dup.zip"), 2, "Game");
    o = ArchiveOptions{};
    o.resume_dir = dup;
    scan = scan_archive({zipf("resume_dup.zip")}, o);
    CHECK(scan.ok && scan.repeated_names && scan.kept_files == 0 && scan.kept_bytes == 0);
    const ExtractResult dres = extract_archive({zipf("resume_dup.zip")}, dup, o, &scan);
    CHECK(dres.ok && dres.files_kept == 0 && slurp(dup + "/Game/a.bin") == repeat(blob(1024, 15), 8 << 10));

    // The marker of an app version that did not name the archive: the folder is listed, and nothing in it is taken for granted.
    const std::string old = killed_unpack(games, "Old", zip, 3, "Game/Data");
    spit(old + "/" + kIncompleteMarker, "Pocket VI was unpacking an archive into this folder and did not finish.\n");
    left = find_unfinished_unpacks(games);
    CHECK(left.size() == 1 && left[0].dir == old && left[0].archive.empty() && unfinished_unpack_of(games, {zip}).empty());
    const ExtractResult ores = extract_archive({zip}, old, ArchiveOptions{});
    CHECK(ores.ok && ores.files_kept == 0 && find_unfinished_unpacks(games).empty());
}

static void test_rar_single() {
    {
        const Run r = unpack({rarf("test_read_format_rar.rar")}, "rar4", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.scan.kind == ArchiveKind::Rar4 && r.scan.entries == 5 && r.scan.files == 2 && r.scan.dirs == 2 && r.scan.skipped == 1);
        CHECK(r.scan.unpacked_bytes == 40);
        CHECK_TREE(r.dest, ({"test.txt", "testdir/", "testdir/test.txt", "testemptydir/"}));
        CHECK(slurp(r.dest + "/test.txt") == "test text document\r\n");
        CHECK(slurp(r.dest + "/testdir/test.txt") == "test text document\r\n");
        CHECK(!exists(r.dest + "/testlink"));
    }
    expect_refused(unpack({rarf("test_read_format_rar.rar")}, "rar4req"), "shaders.rpf", "RAR 4 without shaders.rpf");
    {
        const Run r = unpack({rarf("test_read_format_rar5_stored.rar")}, "rar5s", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.scan.kind == ArchiveKind::Rar5);
        CHECK_TREE(r.dest, ({"helloworld.txt"}));
        CHECK(slurp(r.dest + "/helloworld.txt") == "hello libarchive test suite!\n");
    }
    {
        const Run r = unpack({rarf("test_read_format_rar5_compressed.rar")}, "rar5c", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"test.bin"}));
        CHECK(slurp(r.dest + "/test.bin") == pattern(1200, 0));
    }
    {
        const Run r = unpack({rarf("test_read_format_rar5_multiple_files.rar")}, "rar5m", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"test1.bin", "test2.bin", "test3.bin", "test4.bin"}));
        for (int i = 1; i <= 4; ++i) CHECK(slurp(r.dest + "/test" + std::to_string(i) + ".bin") == pattern(4096, i));
    }
    {
        const Run r = unpack({rarf("test_read_format_rar5_symlink.rar")}, "rar5l", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"dir/", "file.txt"}));
        CHECK(r.scan.skipped == 2);
        CHECK(slurp(r.dest + "/file.txt").size() == 5);
    }
    for (const bool locale : {true, false}) {
        // a hard link and a symbolic link next to a file with emoji in its name; RAR 5 hands names over as UTF-8, so this works
        // with and without a UTF-8 locale (the hard link must not turn into an empty file)
        ArchiveOptions o = loose();
        o.try_utf8_locale = locale;
        const Run r = unpack({rarf("test_read_format_rar5_unicode.rar")}, "rar5u", o);
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK_TREE(r.dest, ({"\xF0\x9F\x91\x8B\xF0\x9F\x8C\x8E.txt"}));
        CHECK(r.scan.skipped == 2 && r.scan.files == 1);
    }
}

static void test_rar_multi() {
    const std::vector<std::string> single = {rarf("test_rar_multivolume_single_file.part1.rar"), rarf("test_rar_multivolume_single_file.part2.rar"),
                                             rarf("test_rar_multivolume_single_file.part3.rar")};
    {
        const VolumeSet vs = order_archive_volumes({single[2], single[0], single[1]});
        CHECK_MSG(vs.error.empty(), vs.error);
        const Run r = unpack(vs.paths, "mv4", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.scan.files == 1 && r.scan.unpacked_bytes == 20111);
        CHECK_TREE(r.dest, ({"LibarchiveAddingTest.html"}));
        const std::string html = slurp(r.dest + "/LibarchiveAddingTest.html");
        const std::string tail = "<P STYLE=\"margin-bottom: 0in\"><BR>\n</P>\n</BODY>\n</HTML>";
        CHECK(html.size() == 20111);
        CHECK(html.size() >= tail.size() && html.compare(html.size() - tail.size(), tail.size(), tail) == 0);
    }
    {  // only the first part: the file would come out short; it must not be kept
        const Run r = unpack({single[0]}, "mv4first", loose());
        CHECK(!r.res.ok);
        CHECK_MSG(!r.res.error.empty(), "an error text");
        CHECK(!exists(r.dest));
        std::printf("   RAR 4 first part only: %s\n", r.res.error.c_str());
    }
    {  // parts 1 and 3 handed over directly (the name check would have caught this, so test the reader as well)
        const Run r = unpack({single[0], single[2]}, "mv4gap", loose());
        CHECK(!r.res.ok);
        CHECK(!exists(r.dest));
    }
    // the solid RAR 5 set: nine files, libarchive's published CRC32 values
    std::vector<std::string> solid;
    for (const char* n : {"part01", "part02", "part03", "part04"}) solid.push_back(rarf(("test_read_format_rar5_multiarchive_solid." + std::string(n) + ".rar").c_str()));
    {
        const VolumeSet vs = order_archive_volumes({solid[3], solid[1], solid[0], solid[2]});
        CHECK_MSG(vs.error.empty(), vs.error);
        const Run r = unpack(vs.paths, "mv5", loose());
        CHECK_MSG(r.res.ok, r.res.error);
        CHECK(r.scan.kind == ArchiveKind::Rar5 && r.scan.files == 9);
        const std::map<std::string, uint32_t> crcs = {{"cebula.txt", 0x7E5EC49Eu}, {"test.bin", 0x7cca70cdu}, {"test1.bin", 0x7e13b2c6u},
                                                      {"test2.bin", 0xf166afcbu}, {"test3.bin", 0x9fb123d9u}, {"test4.bin", 0x10c43ed4u},
                                                      {"test5.bin", 0xb9d155f2u}, {"test6.bin", 0x36a448ffu}, {"elf-Linux-ARMv7-ls", 0x886F91EBu}};
        for (const auto& [name, crc] : crcs) {
            CHECK_MSG(exists(r.dest + "/" + name), name);
            CHECK_MSG(crc32_of(slurp(r.dest + "/" + name)) == crc, name);
        }
        CHECK(tree(r.dest).size() == 9);
    }
    {  // the last part missing
        const Run r = unpack({solid[0], solid[1], solid[2]}, "mv5short", loose());
        CHECK(!r.res.ok);
        CHECK(!exists(r.dest));
        std::printf("   RAR 5 set without its last part: %s\n", r.res.error.c_str());
    }
}

static void test_other_formats_in_the_zip_reader() {
    // a RAR file named .zip is unpacked as the RAR it is
    const Run r = unpack({zipf("really_rar.zip")}, "disguised", loose());
    CHECK_MSG(r.res.ok, r.res.error);
    CHECK(r.scan.kind == ArchiveKind::Rar5);
    CHECK(slurp(r.dest + "/helloworld.txt") == "hello libarchive test suite!\n");
}

int main(int argc, char** argv) {
    // The fixtures (tools/ios/make_archive_fixtures.py OUT_DIR): the argument, else $VIA_ARCHIVE_FIXTURES, else /tmp/via-archive-fixtures.
    // CI's Simulator runner starts every test without arguments and does not hand its environment on, but a Simulator process sees the
    // Mac's /tmp, so the last one is where that job puts them.
    if (argc > 2) {
        std::fprintf(stderr, "usage: %s [FIXTURE_DIR]\n", argv[0]);
        return 2;
    }
    const char* env_fx = std::getenv("VIA_ARCHIVE_FIXTURES");
    g_fx = argc == 2 ? argv[1] : (env_fx && *env_fx ? env_fx : "/tmp/via-archive-fixtures");
    struct stat fxst;
    if (::stat((g_fx + "/zip").c_str(), &fxst) != 0 || !S_ISDIR(fxst.st_mode)) {
        std::fprintf(stderr, "no archive fixtures in %s (tools/ios/make_archive_fixtures.py OUT_DIR makes them)\n", g_fx.c_str());
        return 2;
    }
    ::umask(022);
    // scratch space: $TMPDIR (a Simulator app's own temporary folder), else /tmp
    const char* env_tmp = std::getenv("TMPDIR");
    std::string tmpl = (env_tmp && *env_tmp ? std::string(env_tmp) : std::string("/tmp"));
    while (tmpl.size() > 1 && tmpl.back() == '/') tmpl.pop_back();
    tmpl += "/via-archive-test-XXXXXX";
    std::vector<char> tmplbuf(tmpl.begin(), tmpl.end());
    tmplbuf.push_back('\0');
    const char* made = ::mkdtemp(tmplbuf.data());
    if (!made) {
        std::perror("mkdtemp");
        return 2;
    }
    g_tmp = made;
    g_shaders = blob(300 * 1024, 1);
    g_exe = blob(4096, 2);
    g_big = repeat(blob(1024, 7), 3072);

    test_library();
    test_sniff();
    test_sanitize();
    test_folder_names();
    test_volume_order();
    test_zip_package("basic_deflate.zip", true);
    test_zip_package("basic_stored.zip", true);
    test_zip_package("zip64.zip", true);
    test_zip_package("basic_bzip2.zip", false);  // depends on the library's build: refused cleanly or unpacked correctly
    test_zip_package("basic_lzma.zip", false);
    test_progress_and_cancel();
    test_zip_names();
    test_zip_requirements();
    test_bad_archives();
    test_merge_into_existing();
    test_resume();
    test_rar_single();
    test_rar_multi();
    test_other_formats_in_the_zip_reader();

    std::error_code ec;
    fs::remove_all(g_tmp, ec);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
