#pragma once

// Unpacks a ZIP or RAR archive the user already has into a folder inside the app, so that the unpacked folder can be used
// as the game folder (Library, "Import archive"). Pure C++17 on top of the system libarchive (LibArchiveApi.h); the UIKit
// app only calls it, and every rule below is tested on a plain host (ios/App/tests/archive_extract_test.cpp).
//
// What it does and does not do:
//   * Formats: ZIP (stored, deflate, and whatever the system library adds: bzip2, lzma ...), RAR 4 and RAR 5, one file or
//     a multi-part RAR (name.part1.rar, name.part2.rar ... or name.rar, name.r00, name.r01 ...). Nothing else: no 7z, no
//     tar, no torrent, no download of any kind. The input is always a local file the user picked.
//   * Password-protected archives are reported as "not supported" and nothing is written. There is no password prompt and
//     no attempt to get past one.
//   * Only regular files and folders are created. Links, devices and the like are skipped (and counted), file modes and
//     owners are not taken from the archive.
//   * Every entry name is made safe before anything is written: backslashes become slashes, a leading slash or drive
//     letter is dropped, "." parts vanish, and a ".." part makes the whole archive refused (nothing is written).
//   * The archive is read twice: first headers only (counts, sizes, encryption, where shaders.rpf is), then the data.
//     A solid RAR must be decompressed for the first pass as well; that is libarchive's rule for solid archives.
//   * A file is written to a temporary name beside its final place and renamed when complete; the total it received has to
//     equal the size the archive declares (a RAR set with a missing part must not leave a short file behind).
//   * A failed or cancelled unpack into a folder that did not exist before removes that folder again. A marker file
//     (.via-import-incomplete) sits in the folder while unpacking, names the archive, and is removed at the end. If the app
//     is killed half-way the marker is how the next launch finds the folder; unpacking the same archive into it again keeps
//     the big files that are complete (kKeepFromBytes) and writes the rest.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace via::app {

enum class ArchiveKind { Unknown, Zip, Rar4, Rar5 };

const char* archive_kind_name(ArchiveKind kind);  // "ZIP", "RAR", "RAR 5", "unknown"

// By the signature at the start of the data / file (ZIP: PK\3\4, PK\5\6, PK\7\10; RAR 4: Rar!\x1A\7\0; RAR 5: Rar!\x1A\7\1\0).
ArchiveKind sniff_archive_bytes(const unsigned char* data, size_t size);
ArchiveKind sniff_archive_file(const std::string& path);

// ---- which files make up the archive ---------------------------------------------------------------------------------
struct VolumeSet {
    ArchiveKind kind = ArchiveKind::Unknown;
    std::vector<std::string> paths;  // in the order the reader needs them (part1 ... partN)
    std::string error;               // empty when the set can be opened
};

// The files the user selected (any order, duplicates allowed) -> one archive, or a plain-language reason it is not one.
VolumeSet order_archive_volumes(const std::vector<std::string>& picked);

// A folder name for the unpacked game, from the first volume's file name ("Game.part01.rar" -> "Game"). Never empty, never
// contains a slash; at most 80 bytes.
std::string suggest_folder_name(const std::vector<std::string>& volumes);

// ---- entry names -----------------------------------------------------------------------------------------------------
struct EntryPath {
    enum class Verdict { Ok, Nothing, Unsafe };
    Verdict verdict = Verdict::Nothing;
    std::string rel;     // Ok: the cleaned relative path, "/" separated, no empty or "." or ".." parts
    std::string reason;  // Unsafe: why (one phrase)
};
EntryPath sanitize_entry_path(const std::string& raw_name);

// ---- scan and unpack -------------------------------------------------------------------------------------------------
struct ArchiveOptions {
    std::string resume_dir;                    // the folder unfinished_unpack_of() found for this archive: what is complete there needs no space
    uint64_t free_bytes = 0;                   // space available for the unpacked data; 0 = unknown, do not check
    uint64_t reserve_bytes = 256ull << 20;     // kept free on top of the unpacked size
    uint64_t max_entries = 1000000;            // refuse an archive with more entries than this
    bool require_shaders_rpf = true;           // a new game folder must contain shaders.rpf (the engine's package); false to add to one
    // libarchive converts names to the thread's locale, and an app's locale is "C" (ASCII): a ZIP name with Arabic, Chinese or
    // accented letters then comes back without any name at all. While scanning/unpacking, the calling thread switches to a UTF-8
    // locale when the system has one (restored afterwards); this is the switch to turn that off (tests use it to stand in for a
    // system without one). Without a UTF-8 locale such an archive is refused, never unpacked with names missing.
    bool try_utf8_locale = true;
};

struct Progress {
    enum class Phase { Checking, Writing };
    Phase phase = Phase::Checking;
    uint64_t files_done = 0;   // Checking: entries looked at. Writing: files finished.
    uint64_t files_total = 0;  // 0 while unknown (Checking)
    uint64_t bytes_done = 0;   // Writing: bytes written
    uint64_t bytes_total = 0;  // Writing: bytes the archive declares
    const std::string* current = nullptr;  // Writing: the file being written (relative path)
};
// Called often enough to show progress (not for every block). Return false to cancel.
using ProgressFn = std::function<bool(const Progress&)>;

struct ArchiveScan {
    bool ok = false;
    bool cancelled = false;
    std::string error;            // !ok: one or two plain sentences for the user
    ArchiveKind kind = ArchiveKind::Unknown;
    uint64_t entries = 0;         // every header in the archive
    uint64_t files = 0;           // regular files that will be written
    uint64_t dirs = 0;            // folders (explicit entries)
    uint64_t skipped = 0;         // links and special files that will not be created
    uint64_t unpacked_bytes = 0;  // sum of the declared sizes of the files
    uint64_t kept_files = 0;      // of those, files that are complete in resume_dir already
    uint64_t kept_bytes = 0;
    bool repeated_names = false;  // a big file is in the archive twice: which one a folder holds cannot be told, so nothing is kept
    bool has_shaders_rpf = false;
    bool has_game_files = false;  // an .exe or .rpf files: a part of a game, which can be unpacked as the beginning of one
    bool has_archives = false;    // a ZIP or RAR lies in it: the game may be packed twice
    bool not_a_game = false;      // !ok only because shaders.rpf was asked for and is not there: it can still be added to a game
    std::string package_dir;      // folder (relative to the unpack folder, "" = the folder itself) that holds shaders.rpf
    std::vector<std::string> notes;  // short remarks for the user ("2 links skipped")
    uint64_t needed_bytes() const { return unpacked_bytes - kept_bytes; }
};

// Reads headers only (see the note about solid RARs above). `volumes` is the ordered list from order_archive_volumes.
ArchiveScan scan_archive(const std::vector<std::string>& volumes, const ArchiveOptions& opt, const ProgressFn& progress = {});

struct ExtractResult {
    bool ok = false;
    bool cancelled = false;
    std::string error;
    uint64_t files_written = 0;
    uint64_t bytes_written = 0;
    uint64_t files_kept = 0;  // complete already, from an earlier unpack of the same archive that did not finish
    uint64_t skipped = 0;
    std::string package_dir;  // as in ArchiveScan
};

// Unpacks into `dest` (created when missing). `prescan` is the result of scan_archive for the same volumes, to skip the first
// pass; null scans again. A folder that did not exist before is removed again on failure or cancel.
ExtractResult extract_archive(const std::vector<std::string>& volumes, const std::string& dest, const ArchiveOptions& opt,
                              const ArchiveScan* prescan = nullptr, const ProgressFn& progress = {});

// The file that is present in a folder while an unpack is running (and stays if the app dies during it).
constexpr const char* kIncompleteMarker = ".via-import-incomplete";

// ---- an unpack that did not finish -----------------------------------------------------------------------------------
// Files of this size and more are kept when the same archive is unpacked into its folder again. They are flushed before they get their
// final name, so one that has it is whole even after the phone lost power. Smaller files are simply written again.
constexpr uint64_t kKeepFromBytes = 8ull << 20;

struct UnfinishedUnpack {
    std::string dir;       // the folder inside games_root that still has the marker
    std::string archive;   // the file name of the archive (its first part); empty when the marker does not say
};
std::vector<UnfinishedUnpack> find_unfinished_unpacks(const std::string& games_root);

// The folder in games_root that these same files (names and sizes, in the order of order_archive_volumes) were being unpacked into, or "".
std::string unfinished_unpack_of(const std::string& games_root, const std::vector<std::string>& volumes);

// Whether the system libarchive can be used, and what it is ("libarchive 3.7.4 zlib/1.2.12 ..." or why not).
bool archive_library_ready(std::string* detail);

// Whether this system can give the unpacking thread a UTF-8 locale (see ArchiveOptions::try_utf8_locale). When it cannot, archives
// whose file names are not plain ASCII are refused with a clear message.
bool archive_utf8_locale_available();

}  // namespace via::app
