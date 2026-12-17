// Host test of TargetPhones.cpp: which phone is which (the two targets, the ones that are not, the Simulator, junk), the
// thresholds at which a phase of the title fits the memory an app may hold, and the text of the report.
#include "../TargetPhones.h"

#include <cstdio>
#include <string>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static constexpr uint64_t kMiB = 1ull << 20;
static constexpr uint64_t kGiB = 1ull << 30;

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

static void test_classify() {
    {
        const PhoneMatch m = classify_phone("iPhone18,2");
        CHECK(m.phone == Phone::Iphone17ProMax && m.target());
        CHECK(m.name == "iPhone 17 Pro Max" && m.identifier == "iPhone18,2");
    }
    for (const char* id : {"iPhone19,3", "iPhone19,7"}) {
        const PhoneMatch m = classify_phone(id);
        CHECK(m.phone == Phone::Iphone18ProMax && m.target());
        CHECK(m.name == "iPhone 18 Pro Max" && m.identifier == id);
    }
    // Other 17-series models and every older iPhone are not targets.
    for (const char* id : {"iPhone18,1", "iPhone18,3", "iPhone18,4", "iPhone17,2", "iPhone16,2", "iPhone15,3", "iPhone12,1", "iPhone1,1"}) {
        const PhoneMatch m = classify_phone(id);
        CHECK(m.phone == Phone::OtherIphone && !m.target());
        CHECK(m.name == id);
    }
    // A newer identifier that the table does not list: not a target by the table, but named as newer, not as wrong.
    for (const char* id : {"iPhone19,1", "iPhone19,2", "iPhone19,4", "iPhone19,6", "iPhone20,1", "iPhone100,3"}) {
        const PhoneMatch m = classify_phone(id);
        CHECK(m.phone == Phone::NewerIphone && !m.target());
        CHECK(has(m.name, id));
    }
    // The Simulator: DeviceInfo appends " (simulator)" to the model it simulates; it is never a target, whatever it simulates.
    for (const char* id : {"iPhone18,2 (simulator)", "iPhone19,3 (simulator)", "iPhone17,2 (simulator)"}) {
        const PhoneMatch m = classify_phone(id);
        CHECK(m.phone == Phone::Simulator && !m.target());
        CHECK(!has(m.identifier, "simulator"));
        CHECK(has(m.name, "Simulator") && has(m.name, m.identifier.c_str()));
    }
    {
        const PhoneMatch m = classify_phone(" (simulator)");
        CHECK(m.phone == Phone::Simulator && m.identifier.empty() && m.name == "the iOS Simulator");
    }
    // Anything else is not an iPhone: other devices, empty and malformed strings, a number too long to be an identifier.
    for (const char* id : {"", "arm64", "x86_64", "iPad16,3", "Mac16,5", "iPhone", "iPhone18", "iPhone18,", "iPhone,2", "iPhone18,2x",
                           "iPhone18,2 ", " iPhone18,2", "iphone18,2", "iPhone18;2", "iPhone-1,2", "iPhone99999,1", "iPhone1,99999",
                           "iPhone18,2,3"}) {
        const PhoneMatch m = classify_phone(id);
        CHECK(m.phone == Phone::NotAnIphone && !m.target());
        CHECK(!m.name.empty());
    }
}

static void test_phases() {
    const auto& p = memory_phases();
    CHECK(p.size() == 3);
    CHECK(std::string(p[0].key) == "landing" && std::string(p[1].key) == "story" && std::string(p[2].key) == "world");
    for (size_t i = 0; i < p.size(); ++i) {
        CHECK(p[i].need_low > 0 && p[i].need_low <= p[i].need_high);
        CHECK(std::string(p[i].title).size() > 3);
        if (i) CHECK(p[i].need_low > p[i - 1].need_high);  // each phase needs more than the one before
    }
    // The lowest and highest footprint of each phase, as measured on the Mac (host/src/governor/STATUS.md).
    CHECK(p[0].need_low == 4073 * kMiB && p[0].need_high == 4321 * kMiB);
    CHECK(p[1].need_low == 6305 * kMiB && p[1].need_high == 6611 * kMiB);
    CHECK(p[2].need_low == 11000 * kMiB && p[2].need_high == 14029 * kMiB);
}

static void test_fit_boundaries() {
    for (const MemoryPhase& ph : memory_phases()) {
        const uint64_t fits_at = ph.need_high + ph.need_high / 10;
        CHECK(fit_of(0, ph) == Fit::Unknown);
        CHECK(fit_of(1, ph) == Fit::TooSmall);
        CHECK(fit_of(ph.need_low - 1, ph) == Fit::TooSmall);
        CHECK(fit_of(ph.need_low, ph) == Fit::Tight);
        CHECK(fit_of(fits_at - 1, ph) == Fit::Tight);
        CHECK(fit_of(fits_at, ph) == Fit::Fits);
        CHECK(fit_of(64 * kGiB, ph) == Fit::Fits);
        CHECK(fit_of(~0ull, ph) == Fit::Fits);
    }
}

static const FitRow* find(const std::vector<FitRow>& rows, const char* key) {
    for (const FitRow& r : rows)
        if (r.key == key) return &r;
    return nullptr;
}

static void test_evaluate() {
    // Unknown limit (the Simulator): every row says so, and so does the overall answer.
    {
        const auto rows = evaluate_memory_fit(0);
        CHECK(rows.size() == 3);
        for (const FitRow& r : rows) CHECK(r.fit == Fit::Unknown && has(r.title, "not measured") && has(r.detail, "not known"));
        CHECK(overall_fit(rows) == Fit::Unknown);
    }
    // A phone that lets the app hold 12 GiB: the menus and the story load fit, the open world might (Mac range 10.7 to 13.7).
    {
        const auto rows = evaluate_memory_fit(12 * kGiB);
        CHECK(find(rows, "fit_landing")->fit == Fit::Fits);
        CHECK(find(rows, "fit_story")->fit == Fit::Fits);
        CHECK(find(rows, "fit_world")->fit == Fit::Tight);
        CHECK(overall_fit(rows) == Fit::Tight);
        CHECK(has(find(rows, "fit_world")->detail, "10.7 to 13.7 GiB"));
        CHECK(has(find(rows, "fit_world")->detail, "12.0 GiB"));
        CHECK(has(find(rows, "fit_landing")->detail, "4.0 to 4.2 GiB"));
        CHECK(has(find(rows, "fit_story")->detail, "6.2 to 6.5 GiB"));
    }
    // 9 GiB: the title can start, the open world is more than the app may hold.
    {
        const auto rows = evaluate_memory_fit(9 * kGiB);
        CHECK(find(rows, "fit_landing")->fit == Fit::Fits);
        CHECK(find(rows, "fit_story")->fit == Fit::Fits);
        CHECK(find(rows, "fit_world")->fit == Fit::TooSmall);
        CHECK(has(find(rows, "fit_world")->title, "more than this phone lets the app hold"));
        CHECK(overall_fit(rows) == Fit::Tight);
    }
    // 5 GiB: the menus fit, loading a story does not.
    {
        const auto rows = evaluate_memory_fit(5 * kGiB);
        CHECK(find(rows, "fit_landing")->fit == Fit::Fits);
        CHECK(find(rows, "fit_story")->fit == Fit::TooSmall);
        CHECK(overall_fit(rows) == Fit::TooSmall);
    }
    // 2 GiB: nothing fits.
    {
        const auto rows = evaluate_memory_fit(2 * kGiB);
        for (const FitRow& r : rows) CHECK(r.fit == Fit::TooSmall);
        CHECK(overall_fit(rows) == Fit::TooSmall);
    }
    // 20 GiB (a Mac): everything fits.
    {
        const auto rows = evaluate_memory_fit(20 * kGiB);
        for (const FitRow& r : rows) CHECK(r.fit == Fit::Fits && !r.detail.empty() && !r.title.empty());
        CHECK(overall_fit(rows) == Fit::Fits);
    }
    CHECK(overall_fit({}) == Fit::Unknown);
    // Names of the verdicts, used in the report.
    CHECK(std::string(fit_name(Fit::Fits)) == "fits" && std::string(fit_name(Fit::Tight)) == "tight");
    CHECK(std::string(fit_name(Fit::TooSmall)) == "too small" && std::string(fit_name(Fit::Unknown)) == "not measured");
}

static void test_report() {
    {
        const std::string r = format_target_report(classify_phone("iPhone18,2"), 11 * kGiB, 9 * kGiB, evaluate_memory_fit(9 * kGiB));
        CHECK(has(r, "this device: iPhone 17 Pro Max (iPhone18,2) [one of the two targets]"));
        CHECK(has(r, "physical memory: 11.0 GiB"));
        CHECK(has(r, "this app may hold: 9.0 GiB"));
        CHECK(has(r, "fit_landing: fits."));
        CHECK(has(r, "fit_world: too small."));
        CHECK(has(r, "overall: tight"));
    }
    {
        const std::string r = format_target_report(classify_phone("iPhone16,2"), 8 * kGiB, 5 * kGiB, evaluate_memory_fit(5 * kGiB));
        CHECK(has(r, "this device: iPhone16,2 [not one of the two targets]"));
        CHECK(has(r, "overall: too small"));
    }
    {
        // The Simulator knows nothing about a phone's limit; the report says "not known", never a number.
        const std::string r = format_target_report(classify_phone("iPhone17,2 (simulator)"), 0, 0, evaluate_memory_fit(0));
        CHECK(has(r, "the iOS Simulator (as iPhone17,2)") && has(r, "[not one of the two targets]"));
        CHECK(has(r, "physical memory: not known") && has(r, "this app may hold: not known"));
        CHECK(has(r, "overall: not measured"));
    }
}

int main() {
    test_classify();
    test_phases();
    test_fit_boundaries();
    test_evaluate();
    test_report();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
