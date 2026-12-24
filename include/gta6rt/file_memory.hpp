// Memory that lives in a file without a name instead of in the system's anonymous memory.
//
// iOS ends an app by its footprint. That counts the anonymous pages the app touched, compressed ones too, and not the pages of a file
// (xnu-12377.121.6, osfmk/arm/pmap/pmap.c: a page of an object that is not "internal" is credited to `external` alone). A phone has no swap
// either: when memory runs short its kernel writes changed pages of a file to the file and gives their memory to others, while anonymous ones
// can only be compressed. The cost is room on the storage and a slower first touch of each page.
#pragma once

#include <sys/mman.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <string>

namespace gta6rt {

// `bytes` of zeros in a new file of `dir`, mapped readable and writable at `at` (over whatever is there) or anywhere when that is null.
// Null, with errno, when it cannot be made; ENOSPC also when all of it written would leave less than 1 GiB free: a changed page that finds no
// room in the file is lost. The room is free again when the memory is unmapped or the process ends, however it ends.
inline void* map_file_memory(const std::string& dir, std::uint64_t bytes, void* at = nullptr) {
    struct statvfs storage;
    if (statvfs(dir.c_str(), &storage) != 0) return nullptr;
    if (std::uint64_t{storage.f_bavail} * storage.f_frsize < bytes + (std::uint64_t{1} << 30)) {
        errno = ENOSPC;
        return nullptr;
    }
    std::string path = dir + "/memory.XXXXXX";
    const int fd = mkstemp(path.data());
    if (fd < 0) return nullptr;
    unlink(path.c_str());
    void* memory = MAP_FAILED;
    if (ftruncate(fd, static_cast<off_t>(bytes)) == 0)
        memory = mmap(at, bytes, PROT_READ | PROT_WRITE, MAP_SHARED | (at ? MAP_FIXED : 0), fd, 0);
    const int error = errno;
    close(fd);
    errno = error;
    return memory == MAP_FAILED ? nullptr : memory;
}

}  // namespace gta6rt
