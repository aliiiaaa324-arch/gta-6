#pragma once
// Asking a table of address ranges without its lock.
//
// The renderer keeps several tables of ranges that many threads look in and few change: the title's memory, where shaders reach it, the
// buffer behind an address. Each is an ordered map under a reader-writer lock. The title's recording threads ask them several times for
// every buffer they bind, and the submission thread asks for every buffer of every draw, mostly about an address in a range it asked about
// a moment before. Taking such a lock for reading writes to it, so threads that only read still wait for each other, and finding the range
// is a dozen steps from node to node of a map with thousands of them.
//
//   RangeVersions   belongs to the table: one number for each part of the address space, raised for every part a change touches.
//   RangeMemo<T>    belongs to a thread: the ranges, and the gaps between ranges, that it found last, each with the number its part had.
//
// An answer is good while the number of its part is the same. The table raises the numbers while it holds its lock for writing, and an
// answer is kept, with its number, under that lock too: a thread that still reads the old number gets the answer it would have got by
// taking the lock just before the change. A thread that was told of the change (it was handed the address of a new buffer, say) reads the
// new number, because the number was written before the telling.

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace gta6rt {

class RangeVersions {
public:
    static constexpr unsigned kPartShift = 26;  // 64 MiB: a change in one place leaves what is known of the others good
    static constexpr std::size_t kParts = 64;   // parts further apart share a number, which only costs a look in the table

    RangeVersions() : table_(next_table()) {}
    RangeVersions(const RangeVersions&) = delete;
    RangeVersions& operator=(const RangeVersions&) = delete;

    // [lo, hi) was added, removed or given another value. The caller holds the table's lock for writing.
    void changed(std::uint64_t lo, std::uint64_t hi) {
        if (hi <= lo) return;
        const std::uint64_t first = lo >> kPartShift, last = (hi - 1) >> kPartShift;
        const std::uint64_t parts = std::min<std::uint64_t>(last - first + 1, kParts);
        for (std::uint64_t i = 0; i < parts; ++i) parts_[(first + i) % kParts].fetch_add(1, std::memory_order_release);
    }

    std::uint64_t of(std::uint64_t address) const {
        return parts_[(address >> kPartShift) % kParts].load(std::memory_order_acquire);
    }
    // Names the table: an address is not enough, a table made where another one was would be taken for it.
    std::uint64_t table() const { return table_; }

private:
    static std::uint64_t next_table() {
        static std::atomic<std::uint64_t> last{0};
        return last.fetch_add(1, std::memory_order_relaxed) + 1;
    }
    std::uint64_t table_;
    std::array<std::atomic<std::uint64_t>, kParts> parts_{};
};

template <class T>
class RangeMemo {
public:
    constexpr RangeMemo() = default;

    // What the table said of `address`, null when the thread does not know (any more).
    const T* find(const RangeVersions& versions, std::uint64_t address) {
        const std::uint64_t version = versions.of(address);
        // The last answer first: a ring the title takes its constants from is walked through from end to end.
        if (entries_[last_].holds(versions.table(), version, address)) return &entries_[last_].value;
        const std::size_t at = slot(address);
        if (!entries_[at].holds(versions.table(), version, address)) return nullptr;
        last_ = at;
        return &entries_[at].value;
    }

    // `value` is the table's answer for every address of [lo, hi), `address` among them. The caller holds the table's lock (for reading is
    // enough) since before it looked.
    void keep(const RangeVersions& versions, std::uint64_t address, std::uint64_t lo, std::uint64_t hi, const T& value) {
        // One part has one number, so an answer is kept for the part of it that `address` is in.
        const std::uint64_t part = address >> RangeVersions::kPartShift << RangeVersions::kPartShift;
        const std::uint64_t part_last = part + ((std::uint64_t{1} << RangeVersions::kPartShift) - 1);
        last_ = slot(address);
        entries_[last_] = {versions.table(), versions.of(address), std::max(lo, part), std::min(hi - 1, part_last), value};
    }

private:
    struct Entry {
        std::uint64_t table = 0, version = 0;
        std::uint64_t first = 1, last = 0;  // both are of the range
        T value{};
        bool holds(std::uint64_t t, std::uint64_t v, std::uint64_t address) const {
            return address >= first && address <= last && version == v && table == t;
        }
    };
    static constexpr std::size_t kEntries = 64;
    static std::size_t slot(std::uint64_t address) { return std::size_t((address >> 16) * 0x9e3779b97f4a7c15ull >> 58); }

    std::array<Entry, kEntries> entries_{};
    std::size_t last_ = 0;
};

// What a map of ranges (start to entry, starts may repeat and ranges may overlap) says of `address`: the range with the highest start
// that holds it, and the addresses around it, [lo, hi), about which it says the same. `end(entry)` is where an entry's range ends, `most`
// the length of the longest range ever added (the search stops there), or UINT64_MAX.
template <class Ranges>
struct RangeFound {
    typename Ranges::const_iterator at;  // end(): no range holds it
    std::uint64_t lo = 0, hi = UINT64_MAX;
};
template <class Ranges, class End>
RangeFound<Ranges> find_range(const Ranges& ranges, std::uint64_t address, std::uint64_t most, End&& end) {
    RangeFound<Ranges> found{ranges.end()};
    auto it = ranges.upper_bound(address);
    if (it != ranges.end()) found.hi = it->first;
    while (it != ranges.begin()) {
        --it;
        if (address - it->first > most) {  // this one and all below it end before the address
            found.lo = std::max(found.lo, it->first + most);
            return found;
        }
        const std::uint64_t e = end(*it);
        if (address < e) {
            found.at = it;
            found.lo = std::max(found.lo, it->first);
            found.hi = std::min(found.hi, e);
            return found;
        }
        found.lo = std::max(found.lo, e);
    }
    return found;
}

// A count that several threads raise at every call and hardly anyone reads: each thread has a cell of its own (threads past kCells share),
// so that raising it does not take the cache line from the others.
class SpreadCount {
public:
    void add(std::uint64_t n = 1) { cells_[cell()].n.fetch_add(n, std::memory_order_relaxed); }
    std::uint64_t load() const {
        std::uint64_t sum = 0;
        for (const Cell& c : cells_) sum += c.n.load(std::memory_order_relaxed);
        return sum;
    }
    void clear() {
        for (Cell& c : cells_) c.n.store(0, std::memory_order_relaxed);
    }

private:
    static constexpr std::size_t kCells = 16;
    static std::size_t cell() {
        static std::atomic<std::size_t> threads{0};
        static thread_local const std::size_t mine = threads.fetch_add(1, std::memory_order_relaxed) % kCells;
        return mine;
    }
    struct alignas(128) Cell {  // the processors' cache lines are 128 bytes
        std::atomic<std::uint64_t> n{0};
    };
    std::array<Cell, kCells> cells_{};
};

}  // namespace gta6rt
