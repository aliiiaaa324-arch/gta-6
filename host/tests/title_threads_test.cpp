// The places the title's threads get among each other and the engine's own.
#include "../src/title_threads.h"

#include <gta6rt/os.h>
#include <gta6rt/thread_rank.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace host::title;
using gta6rt::Rank;

namespace {
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++failures;
    std::printf("title_threads_test:%d: %s\n", line, what);
}
#define CHECK(x) check((x), #x, __LINE__)

gta6rt_thread_ranks installed{};
}  // namespace

extern "C" gta6rt_status gta6rt_thread_set_ranks(const gta6rt_thread_ranks* ranks) {
    installed = *ranks;
    return GTA6RT_OK;
}

int main() {
    const auto at = [](Rank r) { return int(r); };
    const ThreadRole render = role_of_function(0x23CEFB0), recorder = role_of_function(0x43C4140), jobs = role_of_function(0x221C1F0),
                     streaming = role_of_function(0x2592C40), other = role_of_function(0x2481E90);
    // As the title starts them: the thread that makes the frame at "below normal", the job workers at "highest".
    CHECK(priority_of(render, -1) == at(Rank::frame) && priority_of(render, 1) == at(Rank::frame));
    CHECK(priority_of(recorder, 0) == at(Rank::frame));
    CHECK(priority_of(jobs, 2) == at(Rank::work) && priority_of(jobs, 15) == at(Rank::sound) && priority_of(jobs, -2) == at(Rank::idle));
    CHECK(priority_of(streaming, -1) == at(Rank::idle));
    CHECK(priority_of(other, 15) == at(Rank::frame) && priority_of(other, 1) == at(Rank::sound) && priority_of(other, 0) == at(Rank::work));
    CHECK(priority_of(other, -1) == at(Rank::work) && priority_of(other, -15) == at(Rank::idle));
    CHECK(priority_of(ThreadRole::main, 0) == at(Rank::submit) && priority_of(ThreadRole::none, 2) == 0);
    // What a frame waits for goes first, the sound before the jobs, the jobs before the reads.
    const int order[] = {at(Rank::submit), at(Rank::frame), at(Rank::sound), at(Rank::decode), at(Rank::work), at(Rank::load), at(Rank::idle)};
    for (int i = 1; i < 7; ++i) CHECK(order[i] < order[i - 1]);
    CHECK(order[0] <= 47 && order[6] > 20);

    // An image of nothing but the place every thread starts at.
    std::vector<std::uint8_t> image(0x2215EA0 + 16);
    const auto base = reinterpret_cast<std::uint64_t>(image.data());
    setenv("LEONIDA_THREAD_RANKS", "1", 1);
    rank_threads(base);
    CHECK(!installed.role);  // another build
    const std::uint8_t start[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x65, 0x48, 0x8B, 0x14, 0x25};
    std::memcpy(&image[0x2215EA0], start, sizeof start);
    rank_threads(base);
    CHECK(installed.role && installed.system_priority);
    if (installed.role) {
        const std::uint64_t word = base + 0x23CEFB0, odd = 5;
        const auto role = [&](const char* name, std::uint64_t from, const std::uint64_t* param) {
            return ThreadRole(installed.role(name, from, reinterpret_cast<std::uint64_t>(param), installed.user));
        };
        CHECK(role("", base + 0x2215EA0, &word) == ThreadRole::render);
        CHECK(role("", base + 0x2215EA0, &odd) == ThreadRole::other);
        CHECK(role("", base + 0x43C4140, nullptr) == ThreadRole::recorder);  // not by way of the common start
        CHECK(role("game main", 0, nullptr) == ThreadRole::main);
        CHECK(role("dstorage prepare", 0, nullptr) == ThreadRole::none);
        CHECK(installed.system_priority(std::uint32_t(ThreadRole::render), -1, installed.user) == at(Rank::frame));
    }
    if (failures) return 1;
    std::puts("title_threads_test: ok");
}
