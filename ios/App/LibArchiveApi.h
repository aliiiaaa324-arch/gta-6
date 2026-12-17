#pragma once

// The few libarchive calls the archive import needs, loaded from the system library with dlopen (the iOS SDK ships the
// library as a stub but no header).
//
// Why dlopen and not -larchive: a link-time import that a given iOS version lacks makes dyld refuse to start the whole
// app, and this feature is the least important thing the app does. Loaded at run time, a missing library or symbol turns
// into one sentence on the import screen instead. The prototypes below are checked against the real archive.h /
// archive_entry.h by ios/App/tests/libarchive_abi_check.cpp (CI, host-tests), so a wrong return type (the AArch64 ABI
// does not extend small integers, so `mode_t` matters) cannot slip in.
//
// Only reading ZIP and RAR is wired; nothing here writes to disk or follows links (libarchive's disk writer is not used).

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <string>

extern "C" {
struct archive;
struct archive_entry;
}

namespace via::app::la {

// archive.h return codes
constexpr int kOk = 0;
constexpr int kEof = 1;
constexpr int kRetry = -10;
constexpr int kWarn = -20;
constexpr int kFailed = -25;
constexpr int kFatal = -30;

// archive_entry.h file types (the S_IF* bits of the mode)
constexpr unsigned kIfMt = 0170000;
constexpr unsigned kIfReg = 0100000;
constexpr unsigned kIfDir = 0040000;
constexpr unsigned kIfLnk = 0120000;

struct Api {
    archive* (*read_new)();
    int (*read_support_format_zip)(archive*);
    int (*read_support_format_rar)(archive*);
    int (*read_support_format_rar5)(archive*);  // may be null on a libarchive older than 3.4
    int (*read_open_filenames)(archive*, const char** filenames, size_t block_size);
    int (*read_next_header)(archive*, archive_entry**);
    int (*read_data_block)(archive*, const void** buff, size_t* size, int64_t* offset);
    int (*read_close)(archive*);
    int (*read_free)(archive*);
    const char* (*error_string)(archive*);
    int (*errno_)(archive*);
    const char* (*version_string)();
    const char* (*entry_pathname)(archive_entry*);
    const char* (*entry_pathname_utf8)(archive_entry*);  // may be null: the locale-dependent name is used then
    mode_t (*entry_filetype)(archive_entry*);
    int64_t (*entry_size)(archive_entry*);
    int (*entry_size_is_set)(archive_entry*);
    int (*entry_is_encrypted)(archive_entry*);
    const char* (*entry_hardlink)(archive_entry*);
    const char* (*entry_hardlink_utf8)(archive_entry*);  // may be null; unlike entry_hardlink it does not depend on the locale
};

// Loads the system library once (thread safe). On failure returns nullptr and, when `why` is given, says what is missing.
const Api* load(std::string* why);

}  // namespace via::app::la
