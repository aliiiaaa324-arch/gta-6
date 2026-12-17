// Compile-time check that the prototypes in ios/App/LibArchiveApi.h (the ones the app loads with dlopen, because the iOS SDK has
// no libarchive header) are the ones in the real archive.h / archive_entry.h. Nothing runs: if this file compiles, every function
// pointer type and constant matches. A wrong return type would be a quiet bug (the AArch64 calling convention does not widen
// small integers, so reading mode_t as unsigned int would read garbage), which is why the check exists.
//
// Needs the real headers on the include path: neither the macOS nor the iOS SDK ships them, Homebrew's libarchive has them (CI:
// host-tests installs it when the runner lacks it), Linux has them in libarchive-dev, and the libarchive source tree has them in
// libarchive/ (-I<tree>/libarchive).

#include <archive.h>
#include <archive_entry.h>

#include <type_traits>

#include "LibArchiveApi.h"

namespace la = via::app::la;

#define VIA_SAME(field, fn) static_assert(std::is_same_v<decltype(la::Api::field), decltype(&fn)>, #field " does not match " #fn)

VIA_SAME(read_new, archive_read_new);
VIA_SAME(read_support_format_zip, archive_read_support_format_zip);
VIA_SAME(read_support_format_rar, archive_read_support_format_rar);
VIA_SAME(read_support_format_rar5, archive_read_support_format_rar5);
VIA_SAME(read_open_filenames, archive_read_open_filenames);
VIA_SAME(read_next_header, archive_read_next_header);
VIA_SAME(read_data_block, archive_read_data_block);
VIA_SAME(read_close, archive_read_close);
VIA_SAME(read_free, archive_read_free);
VIA_SAME(error_string, archive_error_string);
VIA_SAME(errno_, archive_errno);
VIA_SAME(version_string, archive_version_string);
VIA_SAME(entry_pathname, archive_entry_pathname);
VIA_SAME(entry_pathname_utf8, archive_entry_pathname_utf8);
VIA_SAME(entry_filetype, archive_entry_filetype);
VIA_SAME(entry_size, archive_entry_size);
VIA_SAME(entry_size_is_set, archive_entry_size_is_set);
VIA_SAME(entry_is_encrypted, archive_entry_is_encrypted);
VIA_SAME(entry_hardlink, archive_entry_hardlink);
VIA_SAME(entry_hardlink_utf8, archive_entry_hardlink_utf8);

static_assert(la::kOk == ARCHIVE_OK);
static_assert(la::kEof == ARCHIVE_EOF);
static_assert(la::kRetry == ARCHIVE_RETRY);
static_assert(la::kWarn == ARCHIVE_WARN);
static_assert(la::kFailed == ARCHIVE_FAILED);
static_assert(la::kFatal == ARCHIVE_FATAL);
static_assert(la::kIfMt == AE_IFMT);
static_assert(la::kIfReg == AE_IFREG);
static_assert(la::kIfDir == AE_IFDIR);
static_assert(la::kIfLnk == AE_IFLNK);

int main() { return 0; }
