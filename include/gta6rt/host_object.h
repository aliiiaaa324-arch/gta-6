#pragma once

/*
 * Is the object behind an interface pointer one the host can call? On arm64 the title's own objects, and ours as the title holds them,
 * have x86 code behind their tables; the processor refuses to run it (SIGBUS at the address of the method). The table of a host object
 * lies in an image of this process.
 */

#include <atomic>
#include <cstdint>

#if defined(__aarch64__) || defined(GTA6RT_HOST_OBJECT_CHECK)
#include <dlfcn.h>
#endif

namespace gta6rt {

// `object` is readable from 64 KiB on: its first word is read.
inline bool callable_host_object(const void* object) {
#if defined(__aarch64__) || defined(GTA6RT_HOST_OBJECT_CHECK)
    if (reinterpret_cast<std::uintptr_t>(object) < 0x10000) return false;
    const void* const table = *static_cast<const void* const*>(object);
    // dladdr takes the loader's lock, and there are some dozens of tables: the ones found good are kept.
    static std::atomic<const void*> good[256];
    std::atomic<const void*>& kept = good[(reinterpret_cast<std::uintptr_t>(table) >> 3) * 0x9E3779B1u >> 7 & 255];
    if (table && kept.load(std::memory_order_relaxed) == table) return true;
    Dl_info info{};
    if (!table || dladdr(table, &info) == 0) return false;
    kept.store(table, std::memory_order_relaxed);
#else
    (void)object;
#endif
    return true;
}

}  // namespace gta6rt
