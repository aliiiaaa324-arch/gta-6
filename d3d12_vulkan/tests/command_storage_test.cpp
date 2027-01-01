// A recorded list's storage (d3d12_vulkan/src/command_list.h, CommandStorage): a held submission keeps the commands of the list it was given
// while the list is reset and recorded again, nothing is copied for it, and the storages go round without growing past their bounds.
//   c++ -std=c++20 -O1 -pthread -Id3d12_vulkan/src d3d12_vulkan/tests/command_storage_test.cpp -o t && ./t
#include "command_list.h"

#include <cstdio>
#include <deque>
#include <thread>

using namespace leonida;

static int g_checks = 0, g_failed = 0;
#define CHECK(x) \
    do { \
        ++g_checks; \
        if (!(x)) { \
            ++g_failed; \
            std::printf("FAILED line %d: %s\n", __LINE__, #x); \
        } \
    } while (0)

static void record(CommandList& list, std::uint32_t mark, std::size_t count) {
    for (std::size_t i = 0; i < count; ++i) CHECK(list.dispatch({1, {}, mark, std::uint32_t(i) + 1, 1}));
}

static bool holds(const CommandList& list, std::uint32_t mark, std::size_t count) {
    const auto commands = list.commands();
    if (commands.size() != count) return false;
    for (std::size_t i = 0; i < count; ++i) {
        const auto* d = std::get_if<Dispatch>(&commands[i]);
        if (!d || d->x != mark || d->y != i + 1) return false;
    }
    return true;
}

static void shared_when_closed() {
    CommandList list;
    CHECK(list.commands().empty());
    record(list, 7, 100);
    CHECK(list.close());
    const Command* const at = list.commands().data();
    CommandList held = list;
    CHECK(held.commands().data() == at);  // the same commands, not a copy
    CHECK(held.closed());
    CHECK(list.reset());
    CHECK(list.commands().empty());
    record(list, 8, 40);
    CHECK(list.commands().data() != at);
    CHECK(holds(held, 7, 100));
    CHECK(holds(list, 8, 40));
    CHECK(!list.reset());  // open
    CHECK(list.close());
    CHECK(!list.close());

    // Nobody else holds it: the list keeps its storage.
    const Command* const own = list.commands().data();
    CHECK(list.reset());
    record(list, 9, 40);
    CHECK(list.commands().data() == own);
    CHECK(holds(list, 9, 40));
}

static void open_lists_are_copied() {
    CommandList list;
    record(list, 1, 5);
    CommandList other = list;
    record(list, 1, 0);
    CHECK(other.commands().data() != list.commands().data());
    CHECK(other.dispatch({1, {}, 1, 6, 1}));
    CHECK(holds(other, 1, 6));
    CHECK(holds(list, 1, 5));
    CommandList third;
    third = other;
    CHECK(holds(third, 1, 6));
    CommandList moved = std::move(third);
    CHECK(holds(moved, 1, 6));
    CHECK(third.commands().empty());  // NOLINT: a list moved from records again
    CHECK(third.dispatch({1, {}, 1, 1, 1}));
    CHECK(holds(third, 1, 1));
}

static void bundles() {
    CommandList bundle, list;
    record(bundle, 3, 10);
    CHECK(!list.execute_bundle(bundle));  // still open
    CHECK(bundle.close());
    CHECK(list.execute_bundle(bundle, 0, 4));
    CHECK(list.execute_bundle(bundle, 4));
    CHECK(holds(list, 3, 10));
    CommandList empty, target;
    CHECK(empty.close());
    CHECK(target.execute_bundle(empty));
    CHECK(target.commands().empty());
    CHECK(!target.execute_bundle(target));
}

static void trimmed() {
    CommandList list;
    record(list, 1, 5000);
    CHECK(list.close());
    CHECK(list.reset(true));  // it held as much as it recorded: kept
    record(list, 2, 10);
    CHECK(list.close());
    CHECK(list.reset(true));  // far more room than the last recording used
    for (int i = 0; i < 8; ++i) {
        record(list, 3, 10);
        CommandList held = list.close() ? list : CommandList();
        CHECK(holds(held, 3, 10));
        CHECK(list.reset(true));
    }
    auto small = CommandStorage::take(10, true);
    CHECK(small->capacity() >= 10 && small->capacity() <= 2 * 10 + 64);
    auto large = CommandStorage::take(3000, true);
    CHECK(large->capacity() >= 3000 && large->capacity() <= 2 * 3000 + 64);
}

static void bounded() {
    // More bytes than may be kept, given back at once: taking them again finds at most the bound's worth.
    const std::size_t each = 4000;
    const std::size_t most = CommandStorage::kMostBytes / (each * sizeof(Command));
    {
        std::vector<CommandStorage> all;
        for (std::size_t i = 0; i < most + 6; ++i) {
            all.push_back(CommandStorage::take(each));
            all.back()->push_back(UavBarrier{i});
        }
    }
    std::size_t again = 0;
    std::vector<CommandStorage> all;
    for (std::size_t i = 0; i < CommandStorage::kMost; ++i) {
        auto s = CommandStorage::take();
        CHECK(s->empty());
        again += s->capacity() >= each;
        all.push_back(std::move(s));
    }
    CHECK(again <= most);
}

// A title's threads record, submit and record again, the queue's thread reads the submissions later.
static void threads() {
    std::mutex mutex;
    std::deque<std::pair<CommandList, std::pair<std::uint32_t, std::size_t>>> held;
    std::atomic<int> recording{4};
    std::atomic<std::size_t> read{0}, wrong{0};
    std::thread queue([&] {
        for (;;) {
            std::pair<CommandList, std::pair<std::uint32_t, std::size_t>> one;
            {
                std::lock_guard lock(mutex);
                if (held.empty()) {
                    if (!recording) return;
                    continue;
                }
                one = std::move(held.front());
                held.pop_front();
            }
            if (!holds(one.first, one.second.first, one.second.second)) ++wrong;
            ++read;
        }
    });
    std::vector<std::thread> titles;
    for (std::uint32_t t = 0; t < 4; ++t)
        titles.emplace_back([&, t] {
            CommandList list;
            for (std::uint32_t n = 0; n < 300; ++n) {
                const std::uint32_t mark = t * 1000 + n + 1;
                const std::size_t count = (n * 37 + t * 11) % 200;
                for (std::size_t i = 0; i < count; ++i) list.dispatch({1, {}, mark, std::uint32_t(i) + 1, 1});
                list.close();
                {
                    std::lock_guard lock(mutex);
                    held.push_back({list, {mark, count}});
                }
                list.reset(n & 1);
            }
            --recording;
        });
    for (auto& t : titles) t.join();
    queue.join();
    CHECK(read == 1200);
    CHECK(wrong == 0);
}

int main() {
    shared_when_closed();
    open_lists_are_copied();
    bundles();
    trimmed();
    bounded();
    threads();
    std::printf("command_storage_test: %d checks, %d failed (a command is %zu bytes)\n", g_checks, g_failed, sizeof(Command));
    return g_failed != 0;
}
