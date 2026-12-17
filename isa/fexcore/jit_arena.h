// The logic of the split ("write through one mapping, run through another") JIT memory of an iPhone with TXM.
//
// Why it exists: on an iPhone with TXM (A15 and newer, iOS 26) the kernel no longer grants a debugged process a mapping that is
// both writable and executable. Memory that runs code has to be "prepared" through the debug connection while the debugger is
// attached, once, up front, and the code has to be written through a second, writable mapping of the same pages while it runs
// through the executable one (the protocol is described in ios/STATUS.md, "JIT on a phone with TXM"). So the engine reserves ONE
// arena in the beginning, prepares all of it, detaches, and from then on gives every executable allocation of FEXCore a piece of
// that arena. Nothing can be prepared later: an arena that is too small is a hard limit, not something that grows.
//
// This header is the platform-independent part and nothing else (no mach, no FEX, no iOS headers), so that it runs and is tested
// on any machine (isa/fexcore/tests/jit_arena_test.cpp, also on Linux with real memory aliasing):
//   - ExtentAllocator  page-granular first-fit allocator of ranges inside the arena, with coalescing;
//   - Arena            the two views of the same pages (run view, write view), allocation through the first, writes through the second;
//   - acquire()        the order in which the arena is made ready, written against an interface (Platform) so the order itself is
//                      testable: the debugger must be attached before anything is prepared, every page is prepared before the
//                      debugger is detached, the arena is handed to FEXCore only after the first run through the run view worked.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace gta6rt::fex::jit {

// The page of every arm64 Apple system: allocations, the prepared granule (the debugger touches one byte per page) and the
// alignment of the arena are all whole pages of this size.
inline constexpr size_t kPage = 16384;

constexpr size_t round_up(size_t v, size_t a) {
    return (v + a - 1) / a * a;
}

// ---- ExtentAllocator ---------------------------------------------------------------------------------------------------

// First-fit allocator of page-multiple ranges inside [0, size). Not thread-safe (Arena adds the lock). An allocation is released
// only as the exact range it was handed out as; anything else is refused and changes nothing, so a stray release can leak but never
// corrupt the free list.
class ExtentAllocator {
public:
    static constexpr size_t npos = ~size_t{0};

    ExtentAllocator() = default;
    explicit ExtentAllocator(size_t size, size_t page = kPage) { reset(size, page); }

    void reset(size_t size, size_t page = kPage) {
        page_ = page;
        size_ = page ? size / page * page : 0;  // whole pages only
        free_.clear();
        live_.clear();
        used_ = peak_ = 0;
        if (size_) free_[0] = size_;
    }

    size_t size() const { return size_; }
    size_t page() const { return page_; }
    size_t used() const { return used_; }
    size_t peak() const { return peak_; }
    size_t free_bytes() const { return size_ - used_; }
    size_t live_count() const { return live_.size(); }
    size_t largest_free() const {
        size_t best = 0;
        for (const auto& e : free_) best = e.second > best ? e.second : best;
        return best;
    }

    // Offset of a new range of at least `bytes` (rounded up to pages), or npos.
    size_t allocate(size_t bytes) {
        if (!bytes || !page_ || bytes > size_) return npos;
        const size_t need = round_up(bytes, page_);
        if (need > size_) return npos;
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if (it->second < need) continue;
            const size_t off = it->first, len = it->second;
            free_.erase(it);
            if (len > need) free_[off + need] = len - need;
            live_[off] = need;
            used_ += need;
            if (used_ > peak_) peak_ = used_;
            return off;
        }
        return npos;
    }

    // Gives a range back. `bytes` is what the caller asked for (it is rounded up the same way). False: not a live allocation.
    bool release(size_t off, size_t bytes) {
        const auto it = live_.find(off);
        if (it == live_.end() || !bytes || it->second != round_up(bytes, page_)) return false;
        size_t len = it->second;
        live_.erase(it);
        used_ -= len;
        auto next = free_.lower_bound(off);
        if (next != free_.end() && off + len == next->first) {  // joins the free range behind it
            len += next->second;
            next = free_.erase(next);
        }
        if (next != free_.begin()) {  // joins the free range in front of it
            const auto prev = std::prev(next);
            if (prev->first + prev->second == off) {
                off = prev->first;
                len += prev->second;
                free_.erase(prev);
            }
        }
        free_[off] = len;
        return true;
    }

    bool is_live(size_t off) const { return live_.count(off) != 0; }

    // Internal consistency, for the tests: the free and live ranges tile [0, size) exactly, free ranges are never adjacent.
    bool consistent() const {
        size_t at = 0, used = 0;
        auto f = free_.begin();
        auto l = live_.begin();
        bool prev_free = false;
        while (f != free_.end() || l != live_.end()) {
            const bool take_free = l == live_.end() || (f != free_.end() && f->first < l->first);
            const auto& e = take_free ? *f : *l;
            if (e.first != at || e.second == 0 || e.second % page_ != 0) return false;
            if (take_free) {
                if (prev_free) return false;
                ++f;
            } else {
                used += e.second;
                ++l;
            }
            prev_free = take_free;
            at += e.second;
        }
        return at == size_ && used == used_;
    }

private:
    size_t page_ = kPage, size_ = 0, used_ = 0, peak_ = 0;
    std::map<size_t, size_t> free_;  // offset -> length
    std::map<size_t, size_t> live_;
};

// ---- Arena -------------------------------------------------------------------------------------------------------------

// The two views of the same pages. `run` is where code is executed and where every address FEXCore holds points; `write` is the
// second mapping the code is written through. Both are `size` bytes, page-aligned, and are not owned (the platform maps and
// unmaps them). Thread-safe.
class Arena {
public:
    Arena() = default;
    Arena(uint8_t* run, uint8_t* write, size_t size) { assign(run, write, size); }

    void assign(uint8_t* run, uint8_t* write, size_t size) {
        std::lock_guard<std::mutex> g(m_);
        run_ = run;
        write_ = write;
        alloc_.reset(size);
    }

    uint8_t* run_base() const { return run_; }
    uint8_t* write_base() const { return write_; }
    size_t size() const { return alloc_.size(); }
    // write address - run address, as the unsigned distance FEXCore adds (wraps like any pointer difference).
    uintptr_t write_delta() const { return reinterpret_cast<uintptr_t>(write_) - reinterpret_cast<uintptr_t>(run_); }

    bool contains(const void* p, size_t len = 1) const {
        const auto a = reinterpret_cast<uintptr_t>(p), b = reinterpret_cast<uintptr_t>(run_);
        return run_ && a >= b && a - b < size() && len <= size() - (a - b);
    }

    // A zeroed range of the run view of at least `bytes`, or nullptr when the arena has no room (it never grows).
    // Zeroed through the write view: freshly mapped memory is zero, reused memory must look the same (an all-zero word is an
    // undefined instruction, so a stale jump into a released range stops at once instead of running old code).
    void* allocate(size_t bytes) {
        std::lock_guard<std::mutex> g(m_);
        const size_t off = alloc_.allocate(bytes);
        if (off == ExtentAllocator::npos) {
            ++refused_;
            return nullptr;
        }
        std::memset(write_ + off, 0, round_up(bytes, kPage));
        return run_ + off;
    }

    // Gives back a range as handed out (the same pointer and the size that was asked for). False if it is not one.
    bool release(void* run_addr, size_t bytes) {
        std::lock_guard<std::mutex> g(m_);
        return contains(run_addr) && alloc_.release(static_cast<size_t>(static_cast<uint8_t*>(run_addr) - run_), bytes);
    }

    // The writable address of the byte at run address `p` (p itself when it is not inside the arena).
    void* writable(const void* p) const {
        return contains(p) ? const_cast<uint8_t*>(static_cast<const uint8_t*>(p)) + write_delta() : const_cast<void*>(p);
    }

    struct Stats {
        size_t size = 0, used = 0, peak = 0, largest_free = 0, live = 0, refused = 0;
    };
    Stats stats() const {
        std::lock_guard<std::mutex> g(m_);
        return {alloc_.size(), alloc_.used(), alloc_.peak(), alloc_.largest_free(), alloc_.live_count(), refused_};
    }

private:
    mutable std::mutex m_;
    uint8_t* run_ = nullptr;
    uint8_t* write_ = nullptr;
    ExtentAllocator alloc_;
    size_t refused_ = 0;
};

// ---- the order in which the arena is made ready ------------------------------------------------------------------------

enum class Stage {
    Debugger,       // wait for the debugger (without it the debug-protocol break instruction ends the process)
    Map,            // create both views
    Prepare,        // have the debugger prepare every page of the run view
    MakeWritable,   // the second view becomes read+write
    Detach,         // tell the debugger it may detach
    Probe,          // write a function through the write view and call it through the run view
    Install,        // hand the arena to FEXCore
    Ready,
};

inline const char* stage_name(Stage s) {
    switch (s) {
    case Stage::Debugger: return "debugger attached";
    case Stage::Map: return "map the two views";
    case Stage::Prepare: return "prepare the pages through the debugger";
    case Stage::MakeWritable: return "make the second view writable";
    case Stage::Detach: return "detach the debugger";
    case Stage::Probe: return "run a function written through the other view";
    case Stage::Install: return "hand the arena to FEXCore";
    case Stage::Ready: return "ready";
    }
    return "?";
}

// What the system under the arena has to provide. One implementation per platform (the iPhone with the debugger protocol, the
// Simulator that stands in for it, a Linux test double); the order of the calls is acquire()'s, and it is what the tests check.
class Platform {
public:
    virtual ~Platform() = default;
    // The process is being debugged (CS_DEBUGGED). Not asked when Options::need_debugger is false.
    virtual bool debugger_attached() = 0;
    virtual void pause_ms(unsigned ms) = 0;
    // Creates the run view and the write view of `bytes` fresh pages. The write view does not have to be writable yet.
    virtual bool map(size_t bytes, std::string& error) = 0;
    // Has the debugger prepare all `bytes` of the run view (one call, the whole arena).
    virtual bool prepare(size_t bytes, std::string& error) = 0;
    virtual bool make_writable(std::string& error) = 0;
    virtual bool detach(std::string& error) = 0;
    // Writes a tiny function through the write view, runs it through the run view, checks its result.
    virtual bool probe(std::string& error) = 0;
    // Makes `arena` the source of FEXCore's executable memory. Only called after everything above worked.
    virtual bool install(std::string& error) = 0;
    // Drops both views again (after a failure; never after install succeeded).
    virtual void unmap() = 0;
    virtual void note(const std::string& line) = 0;
};

struct Options {
    size_t arena_bytes = 0;
    bool need_debugger = true;
    unsigned wait_for_debugger_ms = 0;  // 0: do not wait, fail at once
    unsigned poll_ms = 100;
};

struct Report {
    bool ok = false;
    Stage failed_at = Stage::Debugger;  // meaningful when !ok
    std::string error;
};

// Runs the stages in order. Stops at the first one that fails, drops the views, and says which stage and why.
inline Report acquire(Platform& p, const Options& o) {
    Report r;
    const auto fail = [&](Stage s, const std::string& why, bool unmap) {
        r.ok = false;
        r.failed_at = s;
        r.error = why.empty() ? std::string("failed") : why;
        p.note(std::string("jit: ") + stage_name(s) + ": " + r.error);
        if (unmap) p.unmap();
        return r;
    };
    if (o.arena_bytes == 0 || o.arena_bytes % kPage != 0) return fail(Stage::Map, "the arena size must be a multiple of 16 KiB", false);

    if (o.need_debugger) {
        unsigned waited = 0;
        while (!p.debugger_attached()) {
            if (waited >= o.wait_for_debugger_ms)
                return fail(Stage::Debugger,
                            "no debugger is attached to this process (open StikDebug and let it attach with the universal.js script)", false);
            const unsigned step = o.poll_ms ? o.poll_ms : 100;
            p.pause_ms(step);
            waited += step;
        }
    }
    std::string e;
    if (!p.map(o.arena_bytes, e)) return fail(Stage::Map, e, false);
    if (!p.prepare(o.arena_bytes, e)) return fail(Stage::Prepare, e, true);
    if (!p.make_writable(e)) return fail(Stage::MakeWritable, e, true);
    if (!p.detach(e)) return fail(Stage::Detach, e, true);
    if (!p.probe(e)) return fail(Stage::Probe, e, true);
    if (!p.install(e)) return fail(Stage::Install, e, true);
    r.ok = true;
    r.failed_at = Stage::Ready;
    p.note("jit: ready");
    return r;
}

// ---- sizes -------------------------------------------------------------------------------------------------------------

// FEXCore asks for executable memory in these pieces (SharedCodeBufferManager.cpp, Dispatcher.cpp): one dispatcher of 16 KiB per
// context, and code buffers. A buffer is replaced by a new one when it is full, and the old one is only freed when every thread
// that compiled into it has moved on (FEX keeps a reference per thread), so the arena has to hold the current buffer plus the old
// ones still referenced. These helpers give the sizes that go together.
inline constexpr size_t kDispatcherBytes = 4 * 4096;

// The arena that holds `buffers` code buffers of `buffer_bytes` plus the dispatcher, in whole pages.
constexpr size_t arena_bytes_for(size_t buffer_bytes, unsigned buffers) {
    return round_up(buffer_bytes * buffers + kDispatcherBytes * 2, kPage);
}

// The other way round: the size of one code buffer when an arena of `arena_bytes` is to hold `buffers` of them and the dispatcher
// (whole pages, rounded down; 0 when the arena cannot hold even one buffer of 16 MiB, FEXCore's smallest).
constexpr size_t code_buffer_bytes_for(size_t arena_bytes, unsigned buffers) {
    const size_t reserve = kDispatcherBytes * 2;
    if (!buffers || arena_bytes <= reserve) return 0;
    const size_t each = (arena_bytes - reserve) / buffers / kPage * kPage;
    return each >= (16u << 20) ? each : 0;
}

}  // namespace gta6rt::fex::jit
