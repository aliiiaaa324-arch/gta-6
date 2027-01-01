// gta6rt/range_memo.hpp: what a thread remembers of a table of ranges must be what the table would say, whatever was added, removed or
// changed in between, for the tables that use it: plain ranges, ranges on top of each other, and gaps. Compared with a search of a plain
// list. Then several threads ask while one changes the table: an answer must be one the table gave between the two sides of the question.
#include <gta6rt/range_memo.hpp>

#include <cstdio>
#include <map>
#include <mutex>
#include <random>
#include <shared_mutex>
#include <thread>
#include <vector>

namespace {

unsigned long long g_checks = 0, g_failed = 0;

void check(bool ok, const char* what, unsigned long long at = 0) {
    ++g_checks;
    if (ok) return;
    if (g_failed++ < 10) std::fprintf(stderr, "FAILED: %s (0x%llx)\n", what, at);
}

struct Range {
    std::uint64_t start = 0, end = 0;
    int value = 0;  // 0: none
    bool operator==(const Range& o) const { return start == o.start && end == o.end && value == o.value; }
};

// The way the renderer's tables use it: a multimap of ranges that may overlap, the range with the highest start that holds the address.
class Table {
public:
    explicit Table(bool bounded) : bounded_(bounded) {}
    void add(std::uint64_t start, std::uint64_t bytes, int value) {
        std::unique_lock lock(mutex_);
        map_.emplace(start, Entry{start + bytes, value});
        longest_ = std::max(longest_, bytes);
        versions_.changed(start, start + bytes);
        plain_.push_back({start, start + bytes, value});
    }
    void remove(std::size_t index) {
        std::unique_lock lock(mutex_);
        const Range r = plain_[index];
        plain_.erase(plain_.begin() + std::ptrdiff_t(index));
        auto [lo, hi] = map_.equal_range(r.start);
        for (auto it = lo; it != hi; ++it)
            if (it->second.value == r.value) {
                map_.erase(it);
                break;
            }
        versions_.changed(r.start, r.end);
    }
    Range ask(std::uint64_t address, bool* remembered = nullptr) const {
        static thread_local gta6rt::RangeMemo<Range> memo;
        if (const Range* known = memo.find(versions_, address)) {
            if (remembered) *remembered = true;
            return *known;
        }
        std::shared_lock lock(mutex_);
        const auto found = gta6rt::find_range(map_, address, bounded_ ? longest_ : UINT64_MAX, [](const auto& e) { return e.second.end; });
        Range out;
        if (found.at != map_.end()) out = {found.at->first, found.at->second.end, found.at->second.value};
        if (address < found.hi) memo.keep(versions_, address, found.lo, found.hi, out);
        return out;
    }
    // Later ranges with the same start come first, as in the map searched from above.
    Range plain(std::uint64_t address) const {
        Range best;
        for (const Range& r : plain_)
            if (address >= r.start && address < r.end && (!best.value || r.start >= best.start)) best = r;
        return best;
    }
    std::size_t size() const { return plain_.size(); }

private:
    struct Entry {
        std::uint64_t end;
        int value;
    };
    bool bounded_;
    mutable std::shared_mutex mutex_;
    std::multimap<std::uint64_t, Entry> map_;
    std::uint64_t longest_ = 0;
    gta6rt::RangeVersions versions_;
    std::vector<Range> plain_;
};

void against_a_plain_list(unsigned seed, bool bounded) {
    std::mt19937_64 random(seed);
    // Addresses in a few neighbourhoods: the arena at the bottom, two pools on both sides of a part's border, one far above.
    const std::uint64_t part = std::uint64_t{1} << gta6rt::RangeVersions::kPartShift;
    const std::uint64_t homes[] = {0x10000, 5 * part - 0x400000, 5 * part + 0x100000, 0x100'0000'0000ull, 0x100'0000'0000ull + 64 * part};
    const auto near = [&] { return homes[random() % 5] + random() % 0x800000; };
    Table table(bounded);
    int next = 1;
    unsigned long long remembered = 0, asked = 0;
    std::vector<std::uint64_t> recent(16, 0x10000);
    for (int step = 0; step < 60000; ++step) {
        const unsigned what = unsigned(random() % 100);
        if (what < 3) {
            // Mostly small ranges, now and then one that spans several parts, now and then two with one start.
            const std::uint64_t bytes = random() % 20 == 0 ? part * (1 + random() % 80) + random() % 4096 : 1 + random() % 0x40000;
            const std::uint64_t start = random() % 6 == 0 ? recent[random() % recent.size()] & ~std::uint64_t{0xfff} : near();
            table.add(start, bytes, next++);
        } else if (what < 6 && table.size()) {
            table.remove(random() % table.size());
        } else {
            std::uint64_t address = near();
            if (random() % 4) address = recent[random() % recent.size()] + random() % 256;
            recent[random() % recent.size()] = address;
            bool known = false;
            const Range got = table.ask(address, &known), want = table.plain(address);
            ++asked;
            remembered += known;
            check(got == want, known ? "a remembered answer" : "an answer from the table", address);
        }
    }
    check(remembered > asked / 3, "answers are remembered at all", remembered);
}

// A table made where another one was must not be taken for it.
void tables_that_follow_each_other() {
    for (int i = 1; i <= 200; ++i) {
        Table table(false);
        table.add(0x4000, 0x1000, i);
        check(table.ask(0x4010).value == i, "a new table's own answer", unsigned(i));
        check(table.ask(0x4010).value == i, "a new table's own answer, remembered", unsigned(i));
        check(table.ask(0x9000).value == 0, "a new table's gap", unsigned(i));
    }
}

void the_ends_of_the_address_space() {
    Table table(false);
    table.add(UINT64_MAX - 0xffff, 0xfffe, 7);
    check(table.ask(UINT64_MAX - 0xffff).value == 7, "the last range", 0);
    check(table.ask(UINT64_MAX - 0xffff).value == 7, "the last range, remembered", 0);
    check(table.ask(0).value == 0, "address 0 is in no range", 0);
    check(table.ask(0).value == 0, "address 0 is in no range, remembered", 0);
    table.add(0, 16, 8);
    check(table.ask(0).value == 8, "address 0 after a range was added there", 0);
    gta6rt::RangeVersions versions;
    const std::uint64_t before = versions.of(123);
    versions.changed(10, 10);
    check(versions.of(123) == before, "an empty change changes nothing", 0);
    versions.changed(0, UINT64_MAX);
    for (std::uint64_t a = 0; a < 64; ++a) check(versions.of(a << gta6rt::RangeVersions::kPartShift) >= 1, "a change of everything", a);
}

// One thread moves a range's value up, others read: what they get never goes back, and once the writer said a value was out, no reader
// may answer with an older one.
void while_it_changes() {
    std::shared_mutex mutex;
    std::map<std::uint64_t, std::pair<std::uint64_t, int>> map;
    gta6rt::RangeVersions versions;
    std::atomic<int> told{0};
    std::atomic<bool> stop{false};
    std::atomic<unsigned long long> wrong{0}, asked{0};
    map[0x100000] = {0x200000, 0};
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t)
        readers.emplace_back([&, t] {
            static thread_local gta6rt::RangeMemo<int> memo;
            int last = 0;
            std::uint64_t address = 0x100000 + std::uint64_t(t) * 0x1000;
            while (!stop.load(std::memory_order_relaxed)) {
                const int least = told.load(std::memory_order_acquire);
                int got;
                if (const int* known = memo.find(versions, address)) {
                    got = *known;
                } else {
                    std::shared_lock lock(mutex);
                    const auto it = std::prev(map.upper_bound(address));
                    got = it->second.second;
                    memo.keep(versions, address, it->first, it->second.first, got);
                }
                if (got < least || got < last) wrong.fetch_add(1);
                last = got;
                asked.fetch_add(1, std::memory_order_relaxed);
                address = 0x100000 + (address + 0x3370) % 0x100000;
            }
        });
    for (int value = 1; value <= 20000; ++value) {
        {
            std::unique_lock lock(mutex);
            map[0x100000].second = value;
            versions.changed(0x100000, 0x200000);
        }
        told.store(value, std::memory_order_release);
        if (value % 64 == 0) std::this_thread::yield();
    }
    stop = true;
    for (std::thread& t : readers) t.join();
    check(wrong.load() == 0, "no answer older than what was told", wrong.load());
    check(asked.load() > 0, "the readers ran", 0);
}

void counts() {
    gta6rt::SpreadCount count;
    std::vector<std::thread> threads;
    for (int t = 0; t < 20; ++t)
        threads.emplace_back([&] {
            for (int i = 0; i < 5000; ++i) count.add();
            count.add(3);
        });
    for (std::thread& t : threads) t.join();
    check(count.load() == 20 * 5003, "every count is counted once", count.load());
    count.clear();
    check(count.load() == 0, "cleared", 0);
}

}  // namespace

int main() {
    for (unsigned seed = 1; seed <= 6; ++seed) against_a_plain_list(seed, seed & 1);
    tables_that_follow_each_other();
    the_ends_of_the_address_space();
    while_it_changes();
    counts();
    std::printf("range_memo_test: %llu checks, %llu failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
