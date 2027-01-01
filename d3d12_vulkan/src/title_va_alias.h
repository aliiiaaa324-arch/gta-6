#pragma once
// Buffer addresses in the title's own memory and the console VA a translated shader reaches them by
// (docs/d3d12_vulkan.md section 3.3, "Title-chosen addresses").
//
// A translated shader computes heap_base + console_va, with heap_base the GPU address arena's device address. The
// layer chooses every console VA it hands out, so they all land in the arena. The title does not always use them:
//   - device slot 133 places a buffer at the CPU address of the title's own pages (a user-mode Windows address, far above 4 GiB);
//   - the title points V#s and root views at its own memory (a per-frame constant ring, #8862 section 3.5).
// Both are far past the arena, so heap_base + VA reads nothing the layer made. An address inside such a range is
// therefore replaced, wherever the layer can see it, by the console VA of a GPU copy of that range: its arena offset
// when the copy is an arena range (a slot-133 shadow, or a window of the title's pages copied before every
// submission), or its device address minus heap_base (mod 2^64) when it has its own memory (an imported slot-133
// buffer). Addresses that are not in the title's memory are passed through unchanged.
//
// The table is process-wide, like the title's address space. The device behind it registers two hooks: a resolver
// that makes a GPU copy for an address in the title's memory that has none yet, and a scanner that rewrites the
// buffer V#s of a bound descriptor table before a submission. Without hooks the table only translates what was
// added to it, so it is tested without a GPU (title_va_alias_test).
//
// The title's recording threads ask it for every root view, vertex and index buffer they bind, and what they ask rarely changes: the
// threads remember their last answers (gta6rt/range_memo.hpp), and the hooks are read from a copy that is replaced, not from under a lock.
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <utility>
#include <vector>

#include <gta6rt/range_memo.hpp>

namespace leonida {

class TitleVaAliases {
public:
    // Where the layer saw the address, for the counters.
    enum Kind : unsigned { root_view, created_view, table_view, vertex_view, index_view, bvh_address, kind_count };
    static constexpr const char* kKindNames[kind_count] = {"root view", "created view", "table V#", "vertex view",
                                                           "index view", "BVH build address"};

    // An address in the title's memory: true, with `shader_va` what a shader must be given (0 when no copy can be
    // made: the view is then written with a zero-size range, never with the raw address). False: not the title's
    // memory (an arena VA, a buffer of the layer's).
    using Resolver = bool (*)(void* context, std::uint64_t va, std::uint64_t bytes, std::uint64_t& shader_va);
    using TableScanner = void (*)(void* context, std::uint64_t table_va, std::uint32_t descriptors);

    // [title_va, title_va + bytes) is reached as [shader_va, shader_va + bytes). A range that overlaps a live one
    // replaces it (the title has placed a new buffer over pages it released). False for an empty or wrapping range.
    bool add(std::uint64_t title_va, std::uint64_t bytes, std::uint64_t shader_va) {
        if (!bytes || title_va > UINT64_MAX - bytes) return false;
        std::unique_lock lock(mutex_);
        erase_overlapping(title_va, title_va + bytes);
        ranges_[title_va] = {title_va + bytes, shader_va};
        count_.store(ranges_.size(), std::memory_order_release);
        range_versions_.changed(title_va, title_va + bytes);
        return true;
    }

    // The two addresses of one stream-pool extent (a GPU-only alias and the CPU view of the same pages, gfxgeom
    // section 3): both name the same shader VA, so a title view carrying either resolves to the one mapping.
    bool add_twin(std::uint64_t va, std::uint64_t twin, std::uint64_t bytes, std::uint64_t shader_va) {
        if (va == twin) return add(va, bytes, shader_va);
        const bool first = add(va, bytes, shader_va);
        return add(twin, bytes, shader_va) && first;
    }

    // Forgets the range that starts at title_va, if it still maps to shader_va (a newer range at the same VA keeps
    // its own entry).
    void remove(std::uint64_t title_va, std::uint64_t shader_va) {
        std::unique_lock lock(mutex_);
        const auto it = ranges_.find(title_va);
        if (it == ranges_.end() || it->second.shader_va != shader_va) return;
        const std::uint64_t end = it->second.end;
        ranges_.erase(it);
        invalidations_.fetch_add(1, std::memory_order_release);
        count_.store(ranges_.size(), std::memory_order_release);
        range_versions_.changed(title_va, end);
    }

    // The address a shader must be given for `va` from the ranges added so far: translated inside one, unchanged
    // elsewhere. No copy is made here.
    std::uint64_t shader_va(std::uint64_t va, std::uint64_t bytes = 1) const {
        Held range;
        if (!held(va, range) || bytes > range.end - va) return va;
        return range.shader_va + (va - range.start);
    }

    // The range that holds `va`: true with `shader_va` what `va` becomes and `available` the bytes from `va` to the
    // range's end, all reached through the one copy. False when no range holds `va`.
    bool range_of(std::uint64_t va, std::uint64_t& shader_va, std::uint64_t& available) const {
        Held range;
        if (!held(va, range)) return false;
        shader_va = range.shader_va + (va - range.start);
        available = range.end - va;
        return true;
    }

    // The range that holds `va`, [lo, hi), and where shaders reach `va`. False when none does: then the gap between two ranges (gap()).
    bool way(std::uint64_t va, std::uint64_t& lo, std::uint64_t& hi, std::uint64_t& to) const {
        Held range;
        if (!held(va, range)) {
            gap(va, lo, hi);
            return false;
        }
        lo = range.start;
        hi = range.end;
        to = range.shader_va + (va - range.start);
        return true;
    }

    // Every range, in title-VA order (they never overlap): what a GPU pass that finds title addresses in memory
    // (the BLAS address of a TLAS build's instance descs) translates them with.
    struct Mapping {
        std::uint64_t title_va, end, shader_va;
    };
    void mappings(std::vector<Mapping>& out) const {
        out.clear();
        if (!count_.load(std::memory_order_acquire)) return;
        std::shared_lock lock(mutex_);
        out.reserve(ranges_.size());
        for (const auto& [start, range] : ranges_) out.push_back({start, range.end, range.shader_va});
    }

    // Debug-only inverse lookup. V#s retain 48 bits, so an import below heap_base wraps.
    bool source_of_vsharp(std::uint64_t base, std::uint64_t& title, std::uint64_t& available) const {
        constexpr std::uint64_t mask = (1ull << 48) - 1;
        std::shared_lock lock(mutex_);
        for (const auto& [start, range] : ranges_) {
            const auto delta = (base - range.shader_va) & mask;
            if (delta >= range.end - start) continue;
            title = start + delta;
            available = range.end - title;
            return true;
        }
        return false;
    }

    // The free span around `va` (not in any range): [lo, hi). A copy made for `va` must stay inside it, so it never
    // replaces a range another buffer still uses.
    void gap(std::uint64_t va, std::uint64_t& lo, std::uint64_t& hi) const {
        std::shared_lock lock(mutex_);
        lo = 0;
        hi = UINT64_MAX;
        auto it = ranges_.upper_bound(va);
        if (it != ranges_.end()) hi = it->first;
        if (it != ranges_.begin()) lo = std::prev(it)->second.end;
    }

    // shader_va, and when `va` is in the title's memory with no copy yet, a copy made by the device's resolver.
    // A resolver that cannot back the address (no window or geometry copy fits) answers 0: the view is then written
    // with a zero-size range, never with the raw title address (heap_base + a raw VA is no allocation a shader can
    // read or write). Counted by kind: translated, or in the title's memory and left as it was.
    std::uint64_t resolve(std::uint64_t va, std::uint64_t bytes, Kind kind) {
        if (!va) return va;
        std::uint64_t to = shader_va(va);
        if (to != va) {
            translated_[kind].add();
            return to;
        }
        const Hooks* hooks = hooks_.load(std::memory_order_acquire);
        if (!hooks->resolver || !hooks->resolver(hooks->context, va, bytes, to)) return va;
        (to != va ? translated_ : untranslated_)[kind].add();
        return to;
    }

    // Counts an address that the layer resolves through its buffer index instead (vertex and index views): only
    // whether it is in a title range.
    void note(std::uint64_t va, Kind kind) {
        if (va && shader_va(va) != va) untranslated_[kind].add();
    }

    // Before a submission: the device rewrites the buffer V#s of the `descriptors` slots the root signature declares
    // for the table at `table_va` (a console VA in one of its shader-visible CBV/SRV/UAV heaps).
    void scan_table(std::uint64_t table_va, std::uint32_t descriptors) {
        const Hooks* hooks = hooks_.load(std::memory_order_acquire);
        if (hooks->scanner) hooks->scanner(hooks->context, table_va, descriptors);
    }

    // The scan's cost, per ExecuteCommandLists that had tables to scan.
    void note_scan(std::uint64_t nanoseconds) {
        scans_.fetch_add(1, std::memory_order_relaxed);
        scan_ns_.fetch_add(nanoseconds, std::memory_order_relaxed);
        std::uint64_t seen = scan_max_ns_.load(std::memory_order_relaxed);
        while (nanoseconds > seen && !scan_max_ns_.compare_exchange_weak(seen, nanoseconds)) {
        }
    }
    std::uint64_t scans() const { return scans_.load(std::memory_order_relaxed); }
    std::uint64_t scan_ns() const { return scan_ns_.load(std::memory_order_relaxed); }
    std::uint64_t scan_max_ns() const { return scan_max_ns_.load(std::memory_order_relaxed); }

    // The title's own memory, as the xmem shims hand it out (XMemAlloc, XMemVirtualAlloc, the title's VirtualAlloc):
    // only an address in one of these ranges gets a copy. A base anywhere else (the runtime's own heap, a host DLL)
    // is left as it was and counted.
    void add_title_memory(std::uint64_t base, std::uint64_t bytes) {
        if (!base || !bytes || base > UINT64_MAX - bytes) return;
        std::uint64_t begin = base, end = base + bytes;
        std::unique_lock lock(memory_mutex_);
        // port/: never the layer's own mappings (the GPU address arena's host pages): a garbage V# base that lands in
        // one made the probe take the whole mapping for title memory, and the arena then kept its allocations out of
        // its own host range wherever that lay inside its VA window (s3l5-r4: the arena mapped at 0xc8b4000, so a
        // 448 MiB arena had 201 MiB usable, a 256 MiB one 199 MiB; every S3 run ended on "arena full").
        for (const auto& [own_begin, own_end] : own_)
            if (begin < own_end && own_begin < end) {
                ++own_refused_;
                return;
            }
        // A commit inside a reserved range, or two that overlap, are one range.
        auto it = memory_.upper_bound(begin);
        if (it != memory_.begin() && std::prev(it)->second > begin) --it;
        while (it != memory_.end() && it->first < end) {
            begin = std::min(begin, it->first);
            end = std::max(end, it->second);
            it = memory_.erase(it);
        }
        memory_[begin] = end;
        memory_versions_.changed(begin, end);
    }
    void remove_title_memory(std::uint64_t base) {
        std::unique_lock lock(memory_mutex_);
        const auto it = memory_.find(base);
        if (it == memory_.end()) return;
        const std::uint64_t end = it->second;
        memory_.erase(it);
        memory_versions_.changed(base, end);
    }
    // LOCAL DIAGNOSTIC (mem probe): every title range, [begin, end), in address order.
    std::vector<std::pair<std::uint64_t, std::uint64_t>> title_memory_ranges() const {
        std::shared_lock lock(memory_mutex_);
        return {memory_.begin(), memory_.end()};
    }
    // The title range that holds `va`: [lo, hi). False when none does. An address no allocator reported is given to
    // the memory probe (set_memory_probe), whose range is added on its first hit.
    bool title_memory(std::uint64_t va, std::uint64_t& lo, std::uint64_t& hi) const {
        if (find_title_memory(va, lo, hi)) return true;
        const MemoryProbe probe = probe_.load(std::memory_order_acquire);
        std::uint64_t plo = 0, phi = 0;
        if (!probe || !probe(va, plo, phi) || va < plo || va >= phi) return false;
        const_cast<TitleVaAliases*>(this)->add_title_memory(plo, phi - plo);
        probed_.fetch_add(1, std::memory_order_relaxed);
        return find_title_memory(va, lo, hi);
    }
    // port/: shims_core's xmem reports no allocation (leonida's calls add_title_memory), so the platform names the
    // allocation an address is in instead.
    using MemoryProbe = bool (*)(std::uint64_t va, std::uint64_t& lo, std::uint64_t& hi);
    void set_memory_probe(MemoryProbe probe) { probe_.store(probe, std::memory_order_release); }
    std::uint64_t probed_ranges() const { return probed_.load(std::memory_order_relaxed); }

    // A title that gives a descriptor heap its own backing memory (__XMemAllocationHooks__) writes descriptors there
    // itself, while shaders read the layer's heap. The layer that keeps that mapping registers a source: before a
    // bound table is scanned, it copies the slots the title wrote in its own memory over the layer's copy
    // ([real, real + bytes) is the layer heap's CPU memory). Returns how many slots it copied.
    using DescriptorSource = std::uint64_t (*)(void* context, std::uint8_t* real, std::size_t bytes);
    void set_descriptor_source(void* context, DescriptorSource source) {
        change_hooks([&](Hooks& h) {
            h.source_context = context;
            h.source = source;
            return true;
        });
    }
    void pull_descriptors(std::uint8_t* real, std::size_t bytes) {
        const Hooks* hooks = hooks_.load(std::memory_order_acquire);
        if (hooks->source) pulled_.fetch_add(hooks->source(hooks->source_context, real, bytes), std::memory_order_relaxed);
    }
    std::uint64_t pulled() const { return pulled_.load(std::memory_order_relaxed); }

    // The end of the first title range that overlaps [lo, hi), or 0 when none does. The GPU address arena keeps its
    // own allocations out of these ranges, so one number is never both an arena address and a title address.
    std::uint64_t title_overlap_end(std::uint64_t lo, std::uint64_t hi) const {
        std::shared_lock lock(memory_mutex_);
        auto it = memory_.upper_bound(lo);
        if (it != memory_.begin() && std::prev(it)->second > lo) return std::prev(it)->second;
        if (it != memory_.end() && it->first < hi) return it->second;
        return 0;
    }

    // A vertex or index buffer view at `va`. On the console every page of the title's memory is GPU memory, so a view
    // may name any address: the retail title binds vertex data that lives in its own CPU heap, with no D3D12 resource
    // over it. When `va` is in the title's memory the device's maker makes sure a buffer covers it (found with a
    // debugger: the address a draw could not resolve was a field of a vertex-buffer object in the title's heap,
    // docs/re/answers.md).
    using BufferMaker = void (*)(void* context, std::uint64_t va, std::uint64_t bytes);
    void set_buffer_maker(void* context, BufferMaker maker) {
        change_hooks([&](Hooks& h) {
            h.maker_context = context;
            h.maker = maker;
            return true;
        });
    }
    void clear_buffer_maker(void* context) {
        change_hooks([&](Hooks& h) {
            if (h.maker_context != context) return false;
            h.maker_context = nullptr;
            h.maker = nullptr;
            return true;
        });
    }
    void want_buffer(std::uint64_t va, std::uint64_t bytes) {
        if (!va) return;
        std::uint64_t lo = 0, hi = 0;
        if (!title_memory(va, lo, hi)) return;
        const Hooks* hooks = hooks_.load(std::memory_order_acquire);
        if (hooks->maker) hooks->maker(hooks->maker_context, va, bytes);
    }

    // The first device to register keeps the hooks until it clears them.
    void set_hooks(void* context, Resolver resolver, TableScanner scanner) {
        change_hooks([&](Hooks& h) {
            if (h.context) return false;
            h.context = context;
            h.resolver = resolver;
            h.scanner = scanner;
            return true;
        });
    }
    void clear_hooks(void* context) {
        change_hooks([&](Hooks& h) {
            if (h.context != context) return false;
            h.context = nullptr;
            h.resolver = nullptr;
            h.scanner = nullptr;
            return true;
        });
    }
    // The resolver alone, for a device that scans its descriptor tables itself.
    void set_resolver(void* context, Resolver resolver) { set_hooks(context, resolver, nullptr); }
    void clear_resolver(void* context) { clear_hooks(context); }

    std::size_t size() const { return count_.load(std::memory_order_acquire); }
    std::uint64_t invalidations() const { return invalidations_.load(std::memory_order_acquire); }
    void note_translation(Kind kind, std::uint64_t times = 1) { translated_[kind].add(times); }
    std::uint64_t translated(Kind kind) const { return translated_[kind].load(); }
    std::uint64_t untranslated(Kind kind) const { return untranslated_[kind].load(); }

private:
    struct Range {
        std::uint64_t end;        // exclusive
        std::uint64_t shader_va;  // what the range's first byte becomes
    };

    // One range of the table as a thread keeps it; end 0: none there.
    struct Held {
        std::uint64_t start = 0, end = 0, shader_va = 0;
    };
    // The range that holds `va`. False when none does.
    bool held(std::uint64_t va, Held& out) const {
        if (!count_.load(std::memory_order_acquire)) return false;  // the common case: no title range at all
        static thread_local gta6rt::RangeMemo<Held> memo;
        if (const Held* known = memo.find(range_versions_, va)) {
            out = *known;
            return out.end != 0;
        }
        std::shared_lock lock(mutex_);
        const auto next = ranges_.upper_bound(va);
        const std::uint64_t after = next == ranges_.end() ? UINT64_MAX : next->first;
        out = {};
        std::uint64_t before = 0;
        if (next != ranges_.begin()) {
            const auto it = std::prev(next);
            if (va < it->second.end) {
                out = {it->first, it->second.end, it->second.shader_va};
                memo.keep(range_versions_, va, out.start, out.end, out);
                return true;
            }
            before = it->second.end;
        }
        if (after > va) memo.keep(range_versions_, va, before, after, out);
        return false;
    }

    struct Hooks {
        void* context = nullptr;
        Resolver resolver = nullptr;
        TableScanner scanner = nullptr;
        void* maker_context = nullptr;
        BufferMaker maker = nullptr;
        void* source_context = nullptr;
        DescriptorSource source = nullptr;
    };
    // `change` gets the hooks as they are and answers whether it changed them. Every copy stays until the table goes: a thread may still
    // read an earlier one (a device sets and clears its hooks once).
    template<class Change> void change_hooks(Change&& change) {
        std::lock_guard lock(hook_mutex_);
        auto next = std::make_unique<Hooks>(*hooks_.load(std::memory_order_relaxed));
        if (!change(*next)) return;
        hooks_.store(next.get(), std::memory_order_release);
        hook_copies_.push_back(std::move(next));
    }

    void erase_overlapping(std::uint64_t begin, std::uint64_t end) {
        auto it = ranges_.lower_bound(begin);
        if (it != ranges_.begin()) {
            auto previous = std::prev(it);
            if (previous->second.end > begin) it = previous;
        }
        if (it != ranges_.end() && it->first < end) invalidations_.fetch_add(1, std::memory_order_release);
        while (it != ranges_.end() && it->first < end) {
            range_versions_.changed(it->first, it->second.end);
            it = ranges_.erase(it);
        }
    }

    mutable std::shared_mutex mutex_;
    std::map<std::uint64_t, Range> ranges_;  // by title VA
    gta6rt::RangeVersions range_versions_;   // raised with every change of ranges_, under mutex_
    std::atomic<std::size_t> count_{0};
    std::atomic<std::uint64_t> invalidations_{};
    std::mutex hook_mutex_;  // of those who change the hooks
    Hooks no_hooks_;
    std::atomic<const Hooks*> hooks_{&no_hooks_};
    std::vector<std::unique_ptr<const Hooks>> hook_copies_;
    std::atomic<std::uint64_t> pulled_{0};
    std::array<gta6rt::SpreadCount, kind_count> translated_{};
    std::array<gta6rt::SpreadCount, kind_count> untranslated_{};
    std::atomic<std::uint64_t> scans_{0}, scan_ns_{0}, scan_max_ns_{0};
    bool find_title_memory(std::uint64_t va, std::uint64_t& lo, std::uint64_t& hi) const {
        struct Memory {
            std::uint64_t lo = 0, hi = 0;  // hi 0: not the title's
        };
        static thread_local gta6rt::RangeMemo<Memory> memo;
        if (const Memory* known = memo.find(memory_versions_, va)) {
            if (!known->hi) return false;
            lo = known->lo;
            hi = known->hi;
            return true;
        }
        std::shared_lock lock(memory_mutex_);
        const auto next = memory_.upper_bound(va);
        const std::uint64_t after = next == memory_.end() ? UINT64_MAX : next->first;
        std::uint64_t before = 0;
        if (next != memory_.begin()) {
            const auto it = std::prev(next);
            if (va < it->second) {
                lo = it->first;
                hi = it->second;
                memo.keep(memory_versions_, va, lo, hi, {lo, hi});
                return true;
            }
            before = it->second;
        }
        if (after > va) memo.keep(memory_versions_, va, before, after, {});
        return false;
    }

    mutable std::shared_mutex memory_mutex_;
    gta6rt::RangeVersions memory_versions_;          // raised with every change of memory_, under memory_mutex_
    std::map<std::uint64_t, std::uint64_t> memory_;  // the title's memory: base -> end
    std::vector<std::pair<std::uint64_t, std::uint64_t>> own_;  // port/: the layer's host mappings, [begin, end)
    std::uint64_t own_refused_ = 0;

public:
    // port/: a host range the layer owns (add_title_memory refuses any range that overlaps it); a title range already
    // over it is dropped.
    void add_own_memory(std::uint64_t base, std::uint64_t bytes) {
        if (!base || !bytes) return;
        std::unique_lock lock(memory_mutex_);
        own_.emplace_back(base, base + bytes);
        for (auto it = memory_.begin(); it != memory_.end();) {
            if (it->first >= base + bytes || base >= it->second) {
                ++it;
                continue;
            }
            memory_versions_.changed(it->first, it->second);
            it = memory_.erase(it);
        }
    }
    std::uint64_t own_refused() const {
        std::shared_lock lock(memory_mutex_);
        return own_refused_;
    }

private:
    std::atomic<MemoryProbe> probe_{nullptr};
    mutable std::atomic<std::uint64_t> probed_{0};
};

// The process's table: the device's title ranges and hooks, read by the command lists and descriptor writers.
inline TitleVaAliases& title_va_aliases() {
    static TitleVaAliases aliases;
    return aliases;
}

// One diagnostic per descriptor-writing path.
inline void note_unbacked_view(const char* site, std::uint64_t va, std::uint64_t bytes) {
    static std::mutex mutex;
    static std::map<std::string, bool> sites;
    {
        std::lock_guard lock(mutex);
        if (!sites.emplace(site, true).second) return;
    }
    std::fprintf(stderr, "[rt] d3d12: %s: address 0x%llx (%llu bytes) has no GPU copy; zero records\n",
                 site, static_cast<unsigned long long>(va), static_cast<unsigned long long>(bytes));
}

}  // namespace leonida
