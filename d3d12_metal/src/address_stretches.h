#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

// What the addresses of a stretch name.
//
// The title writes its descriptors into memory and the layer reads every one it changed: where shaders reach the address of a buffer view,
// whether a buffer is behind it, whether a texture's view is there already. Each answer takes a look in two to four tables behind locks,
// some thousand times a pass over that memory. Most views name the same few windows and buffers, and the matrices, colours and counters
// that the title keeps between its descriptors, read as a buffer view, name an address anywhere in 48 bits, hardly ever one where there is
// anything. So an answer is kept with how far it holds on either side, and the next view into the same stretch is settled by a comparison.
namespace leonida {

struct AddressSpan {
    std::uint64_t lo = 0, hi = 0;  // [lo, hi); hi 0: none
};

// Of the addresses `base` in [lo, hi), the 48 bits a buffer view carries.
struct AddressStretch {
    std::uint64_t lo = 0, hi = 0;  // hi 0: none
    std::uint64_t add = 0;         // shaders reach what `base` names at base + add, as far as `hi`
    bool nothing = true;           // it names nothing at all, however long the view is
};

namespace stretch {
inline constexpr std::uint64_t kSign = std::uint64_t{1} << 47, kBits = (std::uint64_t{1} << 48) - 1;
}

// The stretch around `base` in which every base names nothing:
//   free      no memory of the title's
//   unmapped  no range of the title's addresses that shaders reach elsewhere
//   arena     what a base is added to where it is an offset already. Bit 47 may be its sign, so a base with it is taken both ways.
//   gap       gap(address, lo, hi): [lo, hi) around `address` that no buffer touches; false when one holds it
template <class Gap>
AddressStretch nothing_around(std::uint64_t base, AddressSpan free, AddressSpan unmapped, std::uint64_t arena, Gap&& gap) {
    const std::uint64_t half = base & stretch::kSign;  // the signed reading has a jump at bit 47: no stretch goes across it
    AddressStretch out{std::max({half, free.lo, unmapped.lo}), std::min({half + stretch::kSign, free.hi, unmapped.hi})};
    if (base > stretch::kBits || base < out.lo || base >= out.hi) return {};
    const auto keep = [&](std::uint64_t offset) {
        const std::uint64_t at = arena + offset;  // a negative offset wraps
        std::uint64_t lo = 0, hi = 0;
        if (!gap(at, lo, hi)) return false;
        const std::uint64_t below = at - lo, above = hi - at;
        if (below < base) out.lo = std::max(out.lo, base - below);
        if (above < out.hi - base) out.hi = base + above;
        return true;
    };
    if (!keep(base) || (half && !keep(base | ~stretch::kBits))) return {};
    return out;
}

// The stretch around `base`, which names [to, ...) for the shaders, in which every base goes the same way:
//   ways    the range of the title's addresses that shaders reach elsewhere and that holds `base`, or the gap between two when none does
//   buffer  the one behind arena + to, in the GPU's addresses
//   most    the highest offset a view may have that is not negative
inline AddressStretch way_around(std::uint64_t base, std::uint64_t to, AddressSpan ways, std::uint64_t arena, AddressSpan buffer, std::uint64_t most) {
    const std::uint64_t half = base & stretch::kSign, at = arena + to;
    AddressStretch out{std::max(half, ways.lo), std::min(half + stretch::kSign, ways.hi), to - base, false};
    if (base > stretch::kBits || base < out.lo || base >= out.hi || at < buffer.lo || at >= buffer.hi) return {};
    const bool negative = to >= ~(stretch::kBits / 2);
    if (!to || (!negative && to > most)) return {};
    // How far `to` may go down and up: as far as the buffer goes, without the offset changing its sign, leaving what a view can say or
    // becoming 0, which is no address.
    const std::uint64_t below = std::min(at - buffer.lo, negative ? to - ~(stretch::kBits / 2) : to - 1);
    const std::uint64_t above = std::min(buffer.hi - at, negative ? 0 - to : most - to + 1);
    if (below < base) out.lo = std::max(out.lo, base - below);
    if (above < out.hi - base) out.hi = base + above;
    return out;
}

// The stretches found lately, for one thread at a time.
class AddressStretches {
public:
    static constexpr std::size_t kWidest = 4;
    static constexpr unsigned kSlotBits = 8;

    void clear() {
        size_.fill(0);
        ++serial_;
    }

    // The widest in which nothing is named, where nearly all stray data lands. No branches: which of them it is cannot be foreseen.
    bool nothing(std::uint64_t base) const {
        bool in = false;
        for (std::size_t i = 0; i < kWidest; ++i) in |= base - lo_[i] < size_[i];
        return in;
    }

    // The stretch that says what a view of `bytes` at `base` names, null when none kept does.
    const AddressStretch* find(std::uint64_t base, std::uint64_t bytes) const {
        for (const unsigned shift : kShift) {
            const Entry& e = entries_[slot(base, shift)];
            if (e.serial == serial_ && base - e.at.lo < e.at.hi - e.at.lo && (e.at.nothing || bytes <= e.at.hi - base)) return &e.at;
        }
        return nullptr;
    }

    void keep(std::uint64_t base, const AddressStretch& found) {
        if (found.lo >= found.hi) return;
        const std::uint64_t size = found.hi - found.lo;
        entries_[slot(base, kShift[size >= (std::uint64_t{1} << kShift[1]) ? 1 : 0])] = {serial_, found};
        if (!found.nothing || size <= size_[kWidest - 1]) return;
        for (std::size_t i = 0; i < kWidest; ++i)
            if (lo_[i] == found.lo && size_[i] == size) return;
        std::size_t i = kWidest - 1;
        for (; i && size_[i - 1] < size; --i) lo_[i] = lo_[i - 1], size_[i] = size_[i - 1];
        lo_[i] = found.lo, size_[i] = size;
    }

private:
    struct Entry {
        std::uint64_t serial = 0;
        AddressStretch at;
    };
    // By the 64 KiB or, for a stretch that is longer, the 2 MiB an address is in.
    static constexpr std::array<unsigned, 2> kShift{16, 21};
    static std::size_t slot(std::uint64_t base, unsigned shift) {
        return std::size_t((base >> shift) * 0x9e3779b97f4a7c15ull >> (64 - kSlotBits)) + (shift == kShift[1] ? std::size_t{1} << kSlotBits : 0);
    }

    std::array<std::uint64_t, kWidest> lo_{}, size_{};
    std::array<Entry, std::size_t{2} << kSlotBits> entries_{};
    std::uint64_t serial_ = 1;
};

// The texture views known to be in the table of them, asked without its lock. One thread at a time asks and keeps; any may erase.
class KnownViews {
public:
    using Words = std::array<std::uint32_t, 8>;

    KnownViews() : entries_(std::make_unique<Entry[]>(kSlots)), erased_(std::make_unique<std::atomic<std::uint32_t>[]>(kSlots)) {}

    bool holds(const Words& words) const {
        const std::size_t at = slot(words);
        const Entry& e = entries_[at];
        return e.kept && e.erased == erased_[at].load(std::memory_order_acquire) && e.words == words;
    }
    // Before the look in the table; keep() after it, when it was there. What was erased in between is not kept.
    std::uint32_t before(const Words& words) const { return erased_[slot(words)].load(std::memory_order_acquire); }
    void keep(const Words& words, std::uint32_t before) { entries_[slot(words)] = {words, before, true}; }
    // By who erases it from the table, under the table's lock.
    void erase(const Words& words) { erased_[slot(words)].fetch_add(1, std::memory_order_release); }

private:
    struct Entry {
        Words words{};
        std::uint32_t erased = 0;
        bool kept = false;
    };
    static constexpr unsigned kSlotBits = 12;
    static constexpr std::size_t kSlots = std::size_t{1} << kSlotBits;
    static std::size_t slot(const Words& w) {
        const auto two = [&](int i) { return std::uint64_t(w[std::size_t(i)]) | std::uint64_t(w[std::size_t(i) + 1]) << 32; };
        const std::uint64_t h = (two(0) * 0x9e3779b97f4a7c15ull ^ two(2)) * 0xff51afd7ed558ccdull ^ (two(4) * 0xc4ceb9fe1a85ec53ull ^ two(6)) * 0x9e3779b97f4a7c15ull;
        return std::size_t((h ^ h >> 29) * 0xff51afd7ed558ccdull >> (64 - kSlotBits));
    }

    std::unique_ptr<Entry[]> entries_;
    std::unique_ptr<std::atomic<std::uint32_t>[]> erased_;
};

}  // namespace leonida
