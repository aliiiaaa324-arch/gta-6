// Pages of file memory (gta6rt/file_memory.hpp) are brought in before the driver wires them.
//
// iOS may take such a page away at any time and read it back later. When the driver wires a buffer with a page missing, the kernel reads it
// in the middle of that, holding the pages before it, and waits for the file's lock; the system's own sync() holds that lock while it waits
// for pages in use. The BareMetalVI-iOS project met that pair of waits on an iPhone 17 Pro Max, where only a restart of the phone ended it
// (its crates/baremetal-metal/src/wire_ready.rs, GPL-3.0; the rule is taken from there). A read by one of our threads waits for the same lock
// but holds nothing, so every missing page is read once, one byte, by the thread that is about to give the driver the work.
//
// The driver wires what a residency set holds when the set is committed, and all of it again when nothing was committed for a while.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace gta6rt::metal {

// What the rule asks of the system; the test has a system of its own.
struct Pages {
    virtual ~Pages() = default;
    virtual std::uint64_t now_ns() = 0;
    virtual std::size_t page_size() = 0;
    virtual bool file_backed(std::uintptr_t at) = 0;
    virtual bool in_memory(std::uintptr_t at, std::size_t pages, unsigned char* out) = 0;  // 1 in each that is; false: not told
    virtual void read(std::uintptr_t at) = 0;                                              // a byte; an address that is not mapped does no harm
};

class WireReady {
public:
    static constexpr std::uint64_t kLetGo = 1'000'000'000;  // without a commit for this long, the driver may have let go of everything
    static constexpr std::size_t kAtOnce = 512;             // pages asked about in one call
    static constexpr int kPasses = 3;                       // what was brought in first may have gone again

    explicit WireReady(Pages& pages) : pages_(pages) {}

    // Memory under a buffer that is going into the residency set. Only that of files is kept in mind.
    void add(const void* memory, std::uint64_t bytes) {
        const auto at = reinterpret_cast<std::uintptr_t>(memory);
        if (!at || !bytes || !pages_.file_backed(at)) return;
        std::lock_guard lock(mutex_);
        ranges_.push_back({at, bytes});
        any_.store(true, std::memory_order_release);
        fresh_ = true;
    }
    void remove(const void* memory) {
        if (!any_.load(std::memory_order_acquire)) return;
        std::lock_guard lock(mutex_);
        std::erase_if(ranges_, [&](const Range& r) { return r.at == reinterpret_cast<std::uintptr_t>(memory); });
    }

    // Before the commit of the residency set.
    void before_set() {
        if (!any_.load(std::memory_order_acquire)) return;
        std::lock_guard lock(mutex_);
        if (fresh_ || paused()) bring_in();
        fresh_ = false;
        last_.store(pages_.now_ns(), std::memory_order_release);
    }

    // Before the commit of a command buffer.
    void before_commands() {
        if (!any_.load(std::memory_order_acquire)) return;
        if (paused()) {
            std::lock_guard lock(mutex_);
            if (paused()) bring_in();  // else another thread did while this one waited
        }
        last_.store(pages_.now_ns(), std::memory_order_release);
    }

    std::uint64_t brought_in() const { return brought_in_.load(std::memory_order_relaxed); }  // pages, so far
    std::uint64_t looks() const { return looks_.load(std::memory_order_relaxed); }

private:
    struct Range {
        std::uintptr_t at;
        std::uint64_t bytes;
    };
    bool paused() { return pages_.now_ns() >= last_.load(std::memory_order_acquire) + kLetGo; }

    void bring_in() {
        const std::size_t page = pages_.page_size();
        unsigned char state[kAtOnce];
        looks_.fetch_add(1, std::memory_order_relaxed);
        for (int pass = 0; pass < kPasses; ++pass) {
            const std::uint64_t began = pages_.now_ns();
            std::uint64_t missing = 0;
            for (const Range& r : ranges_)
                for (std::uint64_t done = 0; done < r.bytes;) {
                    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(kAtOnce, (r.bytes - done + page - 1) / page));
                    const bool told = pages_.in_memory(r.at + done, n, state);
                    for (std::size_t i = 0; i < n; ++i)
                        if (!told || !(state[i] & 1)) pages_.read(r.at + done + i * page), ++missing;
                    done += std::uint64_t{n} * page;
                }
            brought_in_.fetch_add(missing, std::memory_order_relaxed);
            if (!missing || pages_.now_ns() - began < kLetGo / 2) return;  // quick enough that the first are still there
        }
    }

    Pages& pages_;
    std::mutex mutex_;
    std::vector<Range> ranges_;
    bool fresh_ = false;
    std::atomic<bool> any_{false};
    std::atomic<std::uint64_t> last_{0}, brought_in_{0}, looks_{0};
};

}  // namespace gta6rt::metal
