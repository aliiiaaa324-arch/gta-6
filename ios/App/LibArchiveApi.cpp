#include "LibArchiveApi.h"

#include <dlfcn.h>

#include <mutex>

namespace via::app::la {
namespace {

struct Loaded {
    Api api{};
    bool ok = false;
    std::string why;
};

const Loaded& loaded() {
    static Loaded l;
    static std::once_flag once;
    std::call_once(once, [] {
        // The system library: /usr/lib/libarchive.2.dylib on iOS and macOS (the stub in the SDK has the same install name);
        // the soname of the distribution's package on a Linux host that runs the tests.
        static const char* const kCandidates[] = {
#if defined(__APPLE__)
            "/usr/lib/libarchive.2.dylib", "/usr/lib/libarchive.dylib",
#else
            "libarchive.so.13", "libarchive.so",
#endif
        };
        void* h = nullptr;
        for (const char* c : kCandidates) {
            h = dlopen(c, RTLD_NOW | RTLD_LOCAL);
            if (h) break;
        }
        if (!h) {
            l.why = "This system has no archive library (libarchive), so ZIP and RAR files cannot be unpacked here.";
            return;
        }
        std::string missing;
        auto need = [&](const char* name) -> void* {
            void* p = dlsym(h, name);
            if (!p) missing += std::string(missing.empty() ? "" : ", ") + name;
            return p;
        };
        auto maybe = [&](const char* name) -> void* { return dlsym(h, name); };
#define VIA_LA_NEED(field, name) l.api.field = reinterpret_cast<decltype(l.api.field)>(need(name))
#define VIA_LA_MAYBE(field, name) l.api.field = reinterpret_cast<decltype(l.api.field)>(maybe(name))
        VIA_LA_NEED(read_new, "archive_read_new");
        VIA_LA_NEED(read_support_format_zip, "archive_read_support_format_zip");
        VIA_LA_NEED(read_support_format_rar, "archive_read_support_format_rar");
        VIA_LA_MAYBE(read_support_format_rar5, "archive_read_support_format_rar5");
        VIA_LA_NEED(read_open_filenames, "archive_read_open_filenames");
        VIA_LA_NEED(read_next_header, "archive_read_next_header");
        VIA_LA_NEED(read_data_block, "archive_read_data_block");
        VIA_LA_NEED(read_close, "archive_read_close");
        VIA_LA_NEED(read_free, "archive_read_free");
        VIA_LA_NEED(error_string, "archive_error_string");
        VIA_LA_NEED(errno_, "archive_errno");
        VIA_LA_NEED(version_string, "archive_version_string");
        VIA_LA_NEED(entry_pathname, "archive_entry_pathname");
        VIA_LA_MAYBE(entry_pathname_utf8, "archive_entry_pathname_utf8");
        VIA_LA_NEED(entry_filetype, "archive_entry_filetype");
        VIA_LA_NEED(entry_size, "archive_entry_size");
        VIA_LA_NEED(entry_size_is_set, "archive_entry_size_is_set");
        VIA_LA_NEED(entry_is_encrypted, "archive_entry_is_encrypted");
        VIA_LA_NEED(entry_hardlink, "archive_entry_hardlink");
        VIA_LA_MAYBE(entry_hardlink_utf8, "archive_entry_hardlink_utf8");
#undef VIA_LA_NEED
#undef VIA_LA_MAYBE
        if (!missing.empty()) {
            l.why = "The system archive library is missing functions this app needs (" + missing + ").";
            return;
        }
        l.ok = true;
    });
    return l;
}

}  // namespace

const Api* load(std::string* why) {
    const Loaded& l = loaded();
    if (!l.ok && why) *why = l.why;
    return l.ok ? &l.api : nullptr;
}

}  // namespace via::app::la
