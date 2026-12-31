#pragma once

// Translated code kept between runs ("Keep translated code" in the app): FEXCore's disk cache (Interface/Core/DiskCache.cpp) writes what
// it translated into a folder, and a later run takes it from there instead of translating it again, which is what makes the first minutes
// in a place stutter. Here are the thread it writes with, which FEXCore starts none of without the embedder, and the folder, which belongs
// to one build of the engine, so that code an older one translated is never run.

#include <FEXCore/Config/Config.h>
#include <FEXCore/Utils/Threads.h>
#include <FEXCore/fextl/memory.h>

#include <pthread.h>
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

namespace gta6rt::fex {

// A plain thread for FEXCore's writer, which runs no guest code.
class CacheThread final : public FEXCore::Threads::Thread {
public:
    CacheThread(FEXCore::Threads::ThreadFunc func, void* arg, bool low) {
        auto* start = new Start{func, arg, low};
        running_ = pthread_create(&id_, nullptr, &CacheThread::run, start) == 0;
        if (!running_) delete start;
    }
    ~CacheThread() override {
        if (running_) pthread_detach(id_);
    }
    bool joinable() override { return running_; }
    bool join(void** result) override {
        if (!running_) return false;
        running_ = false;
        return pthread_join(id_, result) == 0;
    }
    bool detach() override {
        if (!running_) return false;
        running_ = false;
        return pthread_detach(id_) == 0;
    }
    bool IsSelf() override { return running_ && pthread_equal(pthread_self(), id_) != 0; }

private:
    struct Start {
        FEXCore::Threads::ThreadFunc func;
        void* arg;
        bool low;
    };
    static void* run(void* p) {
        const Start start = *static_cast<Start*>(p);
        delete static_cast<Start*>(p);
#ifdef __APPLE__
        pthread_setname_np("gta6rt-code-cache");
        if (start.low) pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
        return start.func(start.arg);
    }
    pthread_t id_{};
    bool running_ = false;
};

inline fextl::unique_ptr<FEXCore::Threads::Thread> make_cache_thread(FEXCore::Threads::ThreadFunc func, void* arg, FEXCore::Threads::Flags flags,
                                                                    const char*) {
    return fextl::make_unique<CacheThread>(func, arg, bool(flags.LowPriority));
}

// The folder for GTA6RT_FEX_CODE_CACHE: "1" is <home>/Library/Caches/gta6rt/fex/<build>/, with the folders of other builds removed; a
// path from "/" is used as it is; unset, "0" and anything else: none (empty). A folder grown past `most` bytes starts over.
inline std::string code_cache_folder(const char* choice, const char* home, std::uintmax_t most = 768ull << 20) {
    namespace fs = std::filesystem;
    if (!choice || !*choice) return {};
    std::error_code ec;
    fs::path folder;
    if (!std::strcmp(choice, "1") && home && *home) {
        std::uint64_t stamp = 14695981039346656037ull;  // FNV-1a of when this was built
        for (const char* c = __DATE__ " " __TIME__; *c; ++c) stamp = (stamp ^ static_cast<unsigned char>(*c)) * 1099511628211ull;
        char build[17];
        std::snprintf(build, sizeof build, "%016llx", static_cast<unsigned long long>(stamp));
        const fs::path all = fs::path(home) / "Library/Caches/gta6rt/fex";
        std::vector<fs::path> old;
        for (fs::directory_iterator it(all, ec), end; !ec && it != end; it.increment(ec))
            if (it->path().filename() != build) old.push_back(it->path());
        for (const fs::path& p : old) fs::remove_all(p, ec);
        folder = all / build;
    } else if (choice[0] == '/') {
        folder = choice;
    } else {
        return {};
    }
    std::uintmax_t size = 0;
    ec.clear();
    for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code one;
        if (it->is_regular_file(one))
            if (const std::uintmax_t bytes = it->file_size(one); !one) size += bytes;
    }
    if (size > most) fs::remove_all(folder, ec);
    ec.clear();
    fs::create_directories(folder, ec);
    if (ec) return {};
    std::string path = folder.string();
    if (path.back() != '/') path += '/';
    return path;
}

// Before FEXCore::Context::Context::CreateNewContext(): the cache in `folder`, which ends in '/'.
inline void use_code_cache(const std::string& folder) {
    static const FEXCore::Threads::Pointers threads{.CreateThread = &make_cache_thread, .CleanupAfterFork = [] {}};
    FEXCore::Threads::Thread::SetInternalPointers(threads);
    FEXCore::Config::Set(FEXCore::Config::CONFIG_DISKCACHE, "1");
    FEXCore::Config::Set(FEXCore::Config::CONFIG_DISKCACHEPATH, folder);
}

}  // namespace gta6rt::fex
