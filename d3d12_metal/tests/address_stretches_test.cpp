// What the addresses of a stretch name (d3d12_metal/src/address_stretches.h) against the tables themselves: whatever a stretch says of a
// view must be what a look in every table says of it, at the edges of a stretch most of all. Ranges of the title's that shaders reach
// elsewhere, buffers on either side of the arena and on top of each other, addresses with bit 47. And the views known to be there, with
// threads that erase them.
#include "address_stretches.h"
#include "buffer_va_index.h"

#include <cstdio>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <thread>
#include <vector>

using namespace leonida;

namespace {

std::atomic<long> checks{0}, failed{0};
void check(bool ok, const char* what, std::uint64_t at) {
    ++checks;
    if (ok) return;
    if (failed++ < 20) std::printf("FAILED: %s at 0x%llx\n", what, (unsigned long long)at);
}

constexpr std::uint64_t kSign = stretch::kSign, kBits = stretch::kBits, kEnd = kBits + 1;

struct Ranges : std::map<std::uint64_t, std::pair<std::uint64_t, std::uint64_t>> {  // start -> end and where shaders reach it
    const value_type* at(std::uint64_t va) const {
        const auto it = upper_bound(va);
        return it != begin() && std::prev(it)->second.first > va ? &*std::prev(it) : nullptr;
    }
    AddressSpan gap(std::uint64_t va) const {
        AddressSpan g{0, UINT64_MAX};
        const auto it = upper_bound(va);
        if (it != end()) g.hi = it->first;
        if (it != begin()) g.lo = std::prev(it)->second.first;
        return g;
    }
};

struct Answer {
    enum { nothing, goes, open } what;  // open: more than the tables is needed to say
    std::uint64_t to = 0;
    bool operator==(const Answer&) const = default;
};

struct Tables {
    Ranges memory, ways;
    std::uint64_t arena = 0;
    bool is_signed = false;
    BufferVaIndex<std::uint64_t> index;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> buffers;  // start, size

    bool covered(std::uint64_t at, std::uint64_t bytes) const {
        for (const auto& [start, size] : buffers)
            if (at - start < size && bytes <= size - (at - start)) return true;
        return false;
    }
    bool encodable(std::uint64_t offset, std::uint64_t bytes) const {
        const std::uint64_t limit = is_signed ? kBits / 2 : kBits;
        if (offset <= limit) return bytes - 1 <= limit - offset;
        return offset >= UINT64_MAX - kBits / 2 && bytes - 1 <= kBits / 2 - offset;
    }
    bool backed(std::uint64_t offset, std::uint64_t bytes) const { return encodable(offset, bytes) && covered(arena + offset, bytes); }
    // DeviceState::vsharp_address, look by look.
    Answer slow(std::uint64_t base, std::uint64_t bytes) const {
        if (!base) return {Answer::nothing};
        if (const auto* way = ways.at(base)) {
            const std::uint64_t to = way->second.second + (base - way->first), room = way->second.first - base;
            if (room < bytes) return {Answer::open};
            return to && backed(to, bytes) ? Answer{Answer::goes, to} : Answer{Answer::nothing};
        }
        const std::uint64_t offset = is_signed && (base & kSign) ? base | ~kBits : base;
        if (backed(offset, bytes)) return {Answer::goes, offset};
        if (offset == base && (base & kSign) && backed(base | ~kBits, bytes)) return {Answer::goes, base | ~kBits};
        if (memory.at(base)) return {Answer::open};
        return {Answer::nothing};
    }
    // DeviceState::note_way.
    void note(AddressStretches& kept, std::uint64_t base, std::uint64_t bytes, const Answer& answer) const {
        const auto* way = ways.at(base);
        const AddressSpan span = way ? AddressSpan{way->first, way->second.first} : ways.gap(base);
        if (answer.what == Answer::nothing) {
            if (way || memory.at(base)) return;
            kept.keep(base, nothing_around(base, memory.gap(base), span, arena,
                                           [&](std::uint64_t at, std::uint64_t& lo, std::uint64_t& hi) { return index.gap(at, lo, hi); }));
            return;
        }
        BufferVaIndex<std::uint64_t>::Hit hit{};
        const bool found = index.find(arena + answer.to, hit, bytes) && bytes <= hit.size - (arena + answer.to - hit.start);
        check(found, "the buffer behind the answer is found", base);
        kept.keep(base, way_around(base, answer.to, span, arena, {hit.start, hit.start + hit.size}, is_signed ? kBits / 2 : kBits));
    }
};

void against_the_tables() {
    std::mt19937_64 random(20270101);
    const auto below = [&](std::uint64_t n) { return random() % n; };
    std::uint64_t asked = 0, quick = 0, went = 0;
    for (int round = 0; round < 300; ++round) {
        Tables t;
        t.is_signed = round % 3 == 0;
        t.arena = round % 4 == 0 ? 0x1500200000 : (1 + below(1ull << 20)) << 16;
        for (std::uint64_t i = 0, n = below(60); i < n; ++i) {
            std::uint64_t at = 0x1000 + below(1ull << 40);  // on the arena's side and below it
            if (below(3) == 0) at = t.arena + (1 << 16) + below(1ull << 28);
            if (i && !t.buffers.empty() && below(4) == 0) at = t.buffers[below(t.buffers.size())].first + below(1 << 16);  // on top of another
            const std::uint64_t size = 1 + below(1ull << (8 + below(20)));
            if (at <= t.arena && at + size > t.arena) continue;  // none begins the arena
            t.index.insert(at, size, i);
            t.buffers.push_back({at, size});
        }
        for (std::uint64_t at = (1 << 16) + below(1ull << 36); at < kSign && t.memory.size() < 200;) {
            const std::uint64_t size = (1 + below(64)) << (12 + below(12));
            t.memory[at] = {at + size, 0};
            if (below(3)) {  // a part of it is reached through a buffer, or so the table says
                std::uint64_t to = below(1ull << 32);
                if (!t.buffers.empty() && below(8)) {
                    const auto& [start, bytes] = t.buffers[below(t.buffers.size())];
                    to = start - t.arena + below(bytes);
                }
                const std::uint64_t first = at + below(size);
                t.ways[first] = {std::min(at + size, first + 1 + below(size)), to};
            }
            at += size + (below(4) ? below(1ull << 30) : below(1ull << (30 + below(18))));
        }
        // the table of buffers by itself
        for (int i = 0; i < 200; ++i) {
            std::uint64_t at = below(1ull << 41), lo = 0, hi = 0;
            if (!t.buffers.empty() && below(2)) at = t.buffers[below(t.buffers.size())].first + below(1 << 20) - below(1 << 10);
            const bool free = t.index.gap(at, lo, hi);
            check(free == !t.covered(at, 1), "whether a buffer holds it", at);
            if (!free) continue;
            check(lo <= at && at < hi, "the gap is around it", at);
            check(!t.covered(lo, 1) && !t.covered(hi - 1, 1) && !t.covered(lo + below(hi - lo), 1), "no buffer in the gap", at);
            check(hi == UINT64_MAX || t.covered(hi, 1), "the gap ends at a buffer", at);
        }
        AddressStretches kept;
        std::vector<std::uint64_t> edges{kSign, kEnd - 1, 1};
        for (const auto& [start, r] : t.memory) edges.push_back(start), edges.push_back(r.first);
        for (const auto& [start, r] : t.ways) edges.push_back(start), edges.push_back(r.first);
        for (const auto& [start, size] : t.buffers) edges.push_back(start - t.arena), edges.push_back(start + size - t.arena);
        std::vector<std::uint64_t> starts;
        for (const auto& [start, r] : t.ways) starts.push_back(start);
        for (int i = 0; i < 4000; ++i) {
            std::uint64_t base = random();
            switch (below(5)) {
            case 0: base = below(1ull << 32); break;
            case 1: base = edges[below(edges.size())] + below(5) - 2; break;
            case 2: base = edges[below(edges.size())] + below(1 << 20) - (1 << 19); break;
            case 3: if (!starts.empty()) base = starts[below(std::min<std::size_t>(8, starts.size()))] + below(1 << 14); break;
            default: break;
            }
            base &= kBits;
            std::uint64_t bytes = 1 + below(1ull << below(24));
            if (below(16) == 0) bytes = 1 + below(1ull << 46);
            const Answer answer = t.slow(base, bytes);
            ++asked;
            if (base && kept.nothing(base)) {
                ++quick;
                check(answer == Answer{Answer::nothing}, "said to name nothing", base);
            } else if (const AddressStretch* s = base ? kept.find(base, bytes) : nullptr) {
                ++quick;
                went += !s->nothing;
                if (s->nothing) check(answer == Answer{Answer::nothing}, "a stretch of nothing", base);
                else check(answer.what == Answer::goes && ((answer.to ^ (base + s->add)) & kBits) == 0, "a stretch says where it goes", base);
            } else if (base && answer.what != Answer::open) {
                t.note(kept, base, bytes, answer);
            }
        }
        kept.clear();
        check(!kept.nothing(1) && !kept.find(1, 1) && !kept.nothing(kSign) && !kept.find(kSign, 1), "forgotten", 0);
    }
    const auto free = [](std::uint64_t, std::uint64_t& lo, std::uint64_t& hi) {
        lo = 0, hi = UINT64_MAX;
        return true;
    };
    check(nothing_around(kEnd, {0, UINT64_MAX}, {0, UINT64_MAX}, 0, free).hi == 0, "49 bits are no base", kEnd);
    check(way_around(kEnd, 5, {0, UINT64_MAX}, 0, {0, UINT64_MAX}, kBits).hi == 0, "nor here", kEnd);
    check(way_around(5, 0, {0, UINT64_MAX}, 0, {0, UINT64_MAX}, kBits).hi == 0, "0 is no address", 5);
    std::printf("%llu of %llu views were settled by a comparison, %llu of those go somewhere\n", (unsigned long long)quick, (unsigned long long)asked,
                (unsigned long long)went);
    check(quick * 3 > asked && went * 40 > asked, "enough of them to say that the comparisons were tried", quick);
}

// One thread asks and keeps, two others make and erase what is there: a view held as known was there when it was last asked about or later
// than the last change that the asking thread can know of.
void known_views() {
    using Words = KnownViews::Words;
    KnownViews known;
    std::mutex mutex;
    std::set<Words> table;
    constexpr std::uint32_t kViews = 64;
    const auto words = [](std::uint32_t i) { return Words{i * 977, 7, i, 0x90000000, 0, i ^ 5, 0, 0}; };
    std::array<std::atomic<std::uint32_t>, kViews> erased{};  // told to everyone after the erasure, and before it is made again
    std::array<std::atomic<bool>, kViews> there{};
    std::atomic<bool> done{false};
    std::vector<std::thread> others;
    for (std::uint32_t k = 0; k < 2; ++k)
        others.emplace_back([&, k] {
            std::mt19937 random(k + 1);
            while (!done.load(std::memory_order_relaxed)) {
                const std::uint32_t i = random() % (kViews / 2) * 2 + k;
                std::lock_guard lock(mutex);
                if (there[i].load(std::memory_order_relaxed)) {
                    known.erase(words(i));
                    table.erase(words(i));
                    there[i].store(false, std::memory_order_release);
                    erased[i].fetch_add(1, std::memory_order_release);
                } else {
                    table.insert(words(i));
                    there[i].store(true, std::memory_order_release);
                }
            }
        });
    std::mt19937 random(9);
    long quick = 0;
    for (int n = 0; n < 400000; ++n) {
        const std::uint32_t i = random() % kViews;
        const Words w = words(i);
        // Gone, as this thread was told, and not made again meanwhile: must not be known.
        const std::uint32_t before = erased[i].load(std::memory_order_acquire);
        const bool gone = !there[i].load(std::memory_order_acquire);
        const bool held = known.holds(w);
        if (gone && held) check(erased[i].load(std::memory_order_acquire) != before || there[i].load(std::memory_order_acquire), "erased, and told so", i);
        if (held) {
            ++quick;
            continue;
        }
        const std::uint32_t ticket = known.before(w);
        bool found;
        {
            std::lock_guard lock(mutex);
            found = table.count(w) != 0;
        }
        if (found) known.keep(w, ticket);
    }
    done = true;
    for (auto& t : others) t.join();
    check(quick > 0, "some were known", 0);
    KnownViews fresh;
    const Words w = words(3);
    check(!fresh.holds(w) && !fresh.holds(Words{}), "nothing is known at first", 0);
    fresh.keep(w, fresh.before(w));
    check(fresh.holds(w), "kept", 0);
    const std::uint32_t ticket = fresh.before(w);
    fresh.erase(w);
    check(!fresh.holds(w), "erased", 0);
    fresh.keep(w, ticket);
    check(!fresh.holds(w), "erased between the look and the keeping", 0);
}

}  // namespace

int main() {
    against_the_tables();
    known_views();
    std::printf("address_stretches_test: %ld checks, %ld failed\n", checks.load(), failed.load());
    return failed ? 1 : 0;
}
