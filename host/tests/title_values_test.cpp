// Host test of title_values.cpp on an image of our own: when a value is written, that the title gets its own back, and that no cascade of the
// sun's shadows is left out before its map was cleared. Nothing of the title is in it.
#include "../src/title_values.h"

#include <sys/mman.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace host::title;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

namespace {

constexpr std::uint32_t kEnd = 0x23CF53D, kOver = 0x23CF568, kLoading = 0x23CF2A0, kMainThread = 0x27D9D10;
constexpr std::uint32_t kRenderer = 0x983C0E0, kReset = 0x75DE420, kPeople = 0x6DD5870, kTraffic = 0xA4A7D40, kQueues = 0x76B8FE0;
constexpr std::uint32_t kLampViews = 0x6ADD8F4, kCascades = 0x84DE7DA, kSunMin = 0x84DDBF0;

struct Image {
    static constexpr std::size_t kSize = 0xABCF000;
    std::uint8_t* base;
    Image() {
        void* p = mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) std::puts("FAIL: no memory"), std::exit(1);
        base = static_cast<std::uint8_t*>(p);
        real(kPeople) = real(kTraffic) = 1;
        in<std::uint32_t>(kQueues) = in<std::uint32_t>(kQueues + 4) = 0xDE4F;
        base[kLampViews] = 4, base[kCascades] = 0xFF, real(kSunMin) = 0.0005f;
        in<std::uint64_t>(kRenderer) = 1;
    }
    ~Image() { munmap(base, kSize); }
    template <class T>
    T& in(std::uint32_t at) { return *reinterpret_cast<T*>(base + at); }
    float& real(std::uint32_t at) { return in<float>(at); }
};

std::vector<Held> held(std::initializer_list<std::pair<const char*, double>> all) {
    std::vector<Held> out;
    for (const auto& [key, number] : all) {
        const Value* v = value_named(key);
        CHECK(v);
        const auto bits = bits_of(*v, number);
        CHECK(bits);
        if (v && bits) out.push_back({v, *bits});
    }
    return out;
}

void test_when() {
    Image i;
    Values v(i.base);
    std::string said;
    CHECK(v.answer(kEnd, &said) == 0 && i.real(kPeople) == 1 && said.empty());

    v.hold(held({{"people", 0.25}, {"traffic", 0}, {"lamp_views", 8}, {"queue_mask", 0}}));
    CHECK(i.real(kPeople) == 1);
    CHECK(v.answer(kMainThread, &said) == 0 && v.answer(kLoading, &said) == 0 && i.real(kPeople) == 1);
    {  // no world, no moment
        i.in<std::uint64_t>(kRenderer) = 0;
        v.answer(kEnd, &said);
        CHECK(i.real(kPeople) == 1);
        i.in<std::uint64_t>(kRenderer) = 1;
    }
    v.answer(kEnd, &said);
    CHECK(i.real(kPeople) == 0.25f && i.real(kTraffic) == 0 && i.in<std::uint32_t>(kQueues) == 0 && i.in<std::uint32_t>(kQueues + 4) == 0xDE4F);
    CHECK(i.base[kLampViews] == 4);  // it has room for no more
    CHECK(said == "people 0.25 (the title's 1), traffic 0 (the title's 1), lamp_views 4, queue_mask 0 (the title's 56911)");

    // The second question of the same frame's end is no moment; when the title left the first one out, it is.
    i.real(kPeople) = 2;
    v.answer(kOver, &said);
    CHECK(i.real(kPeople) == 2);
    v.answer(kOver, &said);
    CHECK(i.real(kPeople) == 0.25f);

    // Before the frame's resources are made anew the queues are the title's again, and ours at the next frame's end.
    i.base[kReset] = 1;
    i.in<std::uint32_t>(kQueues + 4) = 0;
    CHECK(v.answer(kOver, &said) == 1 && i.in<std::uint32_t>(kQueues) == 0xDE4F && i.in<std::uint32_t>(kQueues + 4) == 0xDE4F && i.real(kPeople) == 0.25f);
    i.base[kReset] = 0;
    v.answer(kEnd, &said);
    CHECK(i.in<std::uint32_t>(kQueues) == 0);

    // What is no longer asked for is the title's again: what it had, or wrote there itself since (2).
    v.hold(held({{"people", 0.5}}));
    v.answer(kEnd, &said);
    CHECK(i.real(kPeople) == 0.5f && i.real(kTraffic) == 1 && i.in<std::uint32_t>(kQueues) == 0xDE4F && said == "people 0.5 (the title's 2)");
    v.hold({});
    v.answer(kEnd, &said);
    CHECK(i.real(kPeople) == 2 && said == "the title's own");
    i.real(kPeople) = 3;
    v.answer(kEnd, &said);
    CHECK(i.real(kPeople) == 3);
}

// The title makes the targets of its indirect light only while the switch is its 1.
void test_targets() {
    Image i;
    Values v(i.base);
    std::string said;
    std::uint8_t& light = i.base[0x876A0D8];
    const auto reset = [&](std::uint32_t from) {
        i.base[kReset] = 1;
        v.answer(from, &said);
        const std::uint8_t found = light;
        i.base[kReset] = 0;
        return found;
    };
    light = 0;  // not made yet: nothing to take away, and nothing to put there
    v.hold(held({{"indirect", 1}}));
    v.answer(kEnd, &said);
    CHECK(light == 0);
    v.hold(held({{"indirect", 0}}));
    v.answer(kEnd, &said);
    light = 1;
    v.answer(kEnd, &said);
    CHECK(light == 0);
    CHECK(reset(kEnd) == 1 && reset(kOver) == 1 && reset(kMainThread) == 1);
    v.answer(kEnd, &said);
    CHECK(light == 0);
    CHECK(reset(kLoading) == 1);
    CHECK(reset(kOver) == 1);
    v.answer(kEnd, &said);
    v.hold({});
    v.answer(kEnd, &said);
    CHECK(light == 1 && reset(kEnd) == 1);
}

// The sun's shadows as the title draws them: two maps with four parts each, which the scene takes one of.
struct Sun {
    Image& i;
    std::vector<std::uint8_t> phase = std::vector<std::uint8_t>(0x5000);
    bool full[2][4] = {{true, true, true, true}, {true, true, true, true}};
    int map = 0;
    bool night = false;

    explicit Sun(Image& image) : i(image) {
        const std::uint64_t methods = reinterpret_cast<std::uint64_t>(i.base + 0x63DD9C0);
        std::memcpy(phase.data(), &methods, 8);
        phase[0x753] = 1;
        i.in<std::uint64_t>(0x8012A48) = reinterpret_cast<std::uint64_t>(phase.data());
    }

    // One frame: whether the sun shone, and whether a part of the map that was left out still had something in it then.
    std::pair<bool, bool> draw() {
        const std::uint32_t index = i.in<std::uint32_t>(0x8527A90);
        const bool sun = !night && 100.0f >= i.real(kSunMin);
        auto& named = i.in<std::uint64_t>(0x84DF910 + index * 0x3360 + 0x3268);
        if (sun) named = 0x918F0E490 + map * 0x60;
        i.in<std::uint32_t>(0x8527A90) = index ^ 1;
        phase[0x4A05] = sun;
        if (!named) return {sun, false};
        auto& parts = full[(named - 0x918F0E490) / 0x60];
        const unsigned drawn = sun ? i.base[kCascades] & 0xF : 0;
        if (!sun || drawn == 0xF) std::fill(parts, parts + 4, false);
        bool left = false;
        for (int c = 0; c < 4; ++c) {
            if (drawn >> c & 1) parts[c] = true;
            else left |= sun && parts[c];
        }
        return {sun, left};
    }
};

void test_shadows() {
    Image i;
    Sun s(i);
    Values v(i.base);
    std::string said;
    int without = 0, wrong = 0;
    const auto frames = [&](int n) {
        without = wrong = 0;
        while (n--) {
            const auto [sun, left] = s.draw();
            without += !sun, wrong += left;
            v.answer(kEnd, &said);
        }
    };
    frames(5);
    CHECK(!without && !wrong);
    v.hold(held({{"cascades", 0xF1}}));
    frames(20);
    CHECK(without >= 1 && without <= 4 && !wrong);
    CHECK(i.base[kCascades] == 0xF1 && i.real(kSunMin) == 0.0005f);
    frames(20);
    CHECK(!without && !wrong);
    s.map = 1;  // a cutscene
    v.answer(kEnd, &said);
    s.draw();   // its first frame shows what the other map held; from then on the sun waits
    v.answer(kEnd, &said);
    frames(20);
    CHECK(without >= 1 && without <= 4 && !wrong);
    s.map = 0;
    frames(20);
    CHECK(!without && !wrong);

    // The night has no sun of its own to wait for; the maps of a reset are new.
    s.night = true;
    frames(10);
    s.night = false;
    frames(10);
    CHECK(!wrong);
    i.base[kReset] = 1;
    v.answer(kOver, &said);
    i.base[kReset] = 0;
    for (auto& parts : s.full) std::fill(parts, parts + 4, true);
    s.draw();
    v.answer(kEnd, &said);
    frames(20);
    CHECK(without >= 1 && without <= 4 && !wrong);

    v.hold({});
    frames(5);
    CHECK(i.base[kCascades] == 0xFF && !without && !wrong);
    v.hold(held({{"sun_min", 1e9}}));
    frames(1);
    frames(10);
    CHECK(without == 10 && i.base[kCascades] == 0xFF);
}

// The title's list of drawing phases, one of which has the switch.
struct Phases {
    std::vector<std::vector<std::uint64_t>> all;
    std::vector<std::uint64_t> list;
    std::uint64_t manager[2];
    explicit Phases(int count, std::uint32_t kind) {
        for (int n = 0; n < count; ++n) {
            all.emplace_back(0x100);
            all.back()[1] = n == count - 1 ? kind : 0x100u + n;
            list.push_back(reinterpret_cast<std::uint64_t>(all.back().data()));
        }
        manager[0] = reinterpret_cast<std::uint64_t>(list.data()), manager[1] = static_cast<std::uint64_t>(count);
    }
    std::uint8_t& left_out(std::size_t n) { return reinterpret_cast<std::uint8_t*>(all[n].data())[0x751]; }
    std::uint64_t at() const { return reinterpret_cast<std::uint64_t>(manager); }
};
int g_peeks = 0;
bool peek(std::uint64_t from, void* to, std::size_t size) {
    ++g_peeks;
    if (from < 0x10000) return false;
    std::memcpy(to, reinterpret_cast<const void*>(from), size);
    return true;
}

void test_phase() {
    Image i;
    std::string said;
    Phases few(20, 0x13), without(45, 0x14), right(45, 0x13), next(45, 0x13);
    Values v(i.base, &peek);
    v.hold(held({{"rt_off", 1}}));
    v.answer(kEnd, &said);  // the manager is at 1, which is not mapped
    CHECK(g_peeks == 1 && said == "the title's own");
    for (Phases* p : {&few, &without}) {
        i.in<std::uint64_t>(kRenderer) = p->at();
        for (int n = 0; n < 10; ++n) v.answer(kEnd, &said);
        for (std::size_t n = 0; n < p->all.size(); ++n) CHECK(!p->left_out(n));
    }
    const int before = g_peeks;
    v.answer(kEnd, &said);
    CHECK(g_peeks == before);  // it is not looked for in every frame

    i.in<std::uint64_t>(kRenderer) = right.at();
    v.answer(kEnd, &said);
    CHECK(right.left_out(44) == 1 && !right.left_out(0) && !right.left_out(43));
    const int found = g_peeks;
    for (int n = 0; n < 300; ++n) v.answer(kEnd, &said);
    CHECK(g_peeks == found);
    i.in<std::uint64_t>(kRenderer) = 0;  // the renderer goes, and another comes
    v.answer(kEnd, &said);
    i.in<std::uint64_t>(kRenderer) = next.at();
    v.answer(kEnd, &said);
    CHECK(next.left_out(44) == 1);
    v.hold({});
    v.answer(kEnd, &said);
    CHECK(next.left_out(44) == 0);
    v.answer(kEnd, &said);
    CHECK(next.left_out(44) == 0);
    v.hold(held({{"rt_off", 1}}));  // not there yet; it comes while the title loads
    i.in<std::uint64_t>(kRenderer) = without.at();
    v.answer(kEnd, &said);
    without.all[7][1] = 0x13;
    for (int n = 0; n < 130; ++n) v.answer(kEnd, &said);
    CHECK(without.left_out(7) == 1);

    Values none(i.base);  // no way to look safely: nothing is touched
    without.left_out(7) = 0;
    none.hold(held({{"rt_off", 1}}));
    none.answer(kEnd, &said);
    CHECK(without.left_out(7) == 0);
}

void test_object() {
    Image i;
    std::string said;
    std::vector<std::uint8_t> one(0x130), two(0x130);
    i.in<std::uint64_t>(0x8527AA0) = reinterpret_cast<std::uint64_t>(one.data());
    Values v(i.base, &peek);
    v.hold(held({{"sun_half", 1}}));
    v.answer(kEnd, &said);
    CHECK(one[0x109] == 0 && said == "the title's own");  // the code is not the one that has it there
    const std::pair<std::uint32_t, std::vector<std::uint8_t>> code[] = {{0xCC2468, {0x48, 0x89, 0x0D, 0x31, 0x56, 0x86, 0x07}}, {0xCC244B, {0xB9, 0x30, 0x01, 0, 0}},
        {0x688C9D, {0x80, 0xBE, 0x09, 0x01, 0, 0, 0}}, {0x688C3B, {0x8A, 0x96, 0x0A, 0x01, 0, 0}}, {0x688C83, {0x41, 0xC1, 0xE2, 0x08}}};
    for (const auto& [at, bytes] : code) {
        CHECK(one[0x109] == 0);
        std::memcpy(i.base + at, bytes.data(), bytes.size());
        v.answer(kEnd, &said);
    }
    CHECK(one[0x109] == 1);
    i.in<std::uint64_t>(0x8527AA0) = reinterpret_cast<std::uint64_t>(two.data());  // made anew
    v.answer(kEnd, &said);
    CHECK(two[0x109] == 1);
    v.hold({});
    v.answer(kEnd, &said);
    CHECK(two[0x109] == 0);
    i.in<std::uint64_t>(0x8527AA0) = 0;
    v.hold(held({{"sun_half", 1}}));
    v.answer(kEnd, &said);
    CHECK(two[0x109] == 0);
}

}  // namespace

int main() {
    CHECK(!value_named("nothing") && !value_named(""));
    CHECK(!bits_of(*value_named("people"), -1) && !bits_of(*value_named("people"), 5) && !bits_of(*value_named("lamp_views"), 0));
    CHECK(text_of({value_named("cascades"), 0xF1}) == "cascades 241");
    test_when();
    test_targets();
    test_shadows();
    test_phase();
    test_object();
    std::printf("title_values_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
