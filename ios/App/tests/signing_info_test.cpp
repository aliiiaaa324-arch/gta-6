// Host test of SigningInfo.cpp: the rows for every combination of the two readings of an entitlement, the report text, and
// cutting the plist out of a provisioning profile.
#include "../SigningInfo.h"

#include <cstdio>
#include <string>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

static const char* kTask = "get-task-allow";
static const char* kMem = "com.apple.developer.kernel.increased-memory-limit";
static const char* kVa = "com.apple.developer.kernel.extended-virtual-addressing";

static std::vector<EntitlementFact> facts(Tri sig, Tri prof) {
    return {{kTask, sig, prof}, {kMem, sig, prof}, {kVa, sig, prof}};
}

static void test_keys() {
    const auto& k = wanted_entitlements();
    CHECK(k.size() == 3 && k[0] == kTask && k[1] == kMem && k[2] == kVa);
}

static void test_rows() {
    // The app's signature has everything.
    {
        const auto rows = evaluate_signing(facts(Tri::Yes, Tri::Yes), false);
        CHECK(rows.size() == 3);
        CHECK(rows[0].key == kTask && rows[0].title == "get-task-allow: yes");
        CHECK(rows[1].key == kMem && rows[1].title == "increased-memory-limit: yes");
        CHECK(rows[2].key == kVa && rows[2].title == "extended-virtual-addressing: yes");
        for (const SigningRow& r : rows) {
            CHECK(r.level == Level::Ok);
            CHECK(has(r.detail, "Read from the app's signature."));
        }
    }
    // The signature decides over the profile, both ways.
    {
        const auto rows = evaluate_signing(facts(Tri::Yes, Tri::No), false);
        for (const SigningRow& r : rows) CHECK(r.level == Level::Ok && !has(r.detail, "profile allows"));
    }
    {
        const auto rows = evaluate_signing(facts(Tri::No, Tri::Yes), false);
        for (const SigningRow& r : rows) {
            CHECK(r.level == Level::Warn);
            CHECK(has(r.detail, "The profile allows it, but the signing tool left it out of the app's signature."));
        }
    }
    {
        const auto rows = evaluate_signing(facts(Tri::No, Tri::No), false);
        for (const SigningRow& r : rows) CHECK(r.level == Level::Warn && has(r.title, ": no") && !has(r.detail, "profile allows"));
        CHECK(has(rows[0].detail, "get-task-allow"));
        CHECK(has(rows[1].detail, "Increased Memory Limit capability"));
        CHECK(has(rows[2].detail, "reservation may fail"));
    }
    // The signature could not be read: the profile answers, and the row says that.
    {
        const auto yes = evaluate_signing(facts(Tri::Unknown, Tri::Yes), false);
        for (const SigningRow& r : yes) CHECK(r.level == Level::Ok && has(r.detail, "embedded provisioning profile"));
        const auto no = evaluate_signing(facts(Tri::Unknown, Tri::No), false);
        for (const SigningRow& r : no) CHECK(r.level == Level::Warn && has(r.detail, "could not be read"));
    }
    // Neither could be read.
    {
        const auto device = evaluate_signing(facts(Tri::Unknown, Tri::Unknown), false);
        for (const SigningRow& r : device) CHECK(r.level == Level::Info && has(r.title, "not readable") && has(r.detail, "Neither the app's signature"));
        const auto sim = evaluate_signing(facts(Tri::Unknown, Tri::Unknown), true);
        for (const SigningRow& r : sim) CHECK(r.level == Level::Info && has(r.detail, "Simulator"));
        const auto none = evaluate_signing({}, false);  // a key without a fact counts as unknown
        CHECK(none.size() == 3);
        for (const SigningRow& r : none) CHECK(r.level == Level::Info);
    }
    // One entitlement missing, the others there: only that row warns.
    {
        std::vector<EntitlementFact> f = facts(Tri::Yes, Tri::Yes);
        f[1].signature = Tri::No;
        f[1].profile = Tri::No;
        const auto rows = evaluate_signing(f, false);
        CHECK(rows[0].level == Level::Ok && rows[1].level == Level::Warn && rows[2].level == Level::Ok);
    }
}

static void test_report() {
    const std::string r = format_signing_report({{kTask, Tri::Yes, Tri::Yes}, {kMem, Tri::No, Tri::Yes}});
    CHECK(has(r, "get-task-allow: yes / yes\n"));
    CHECK(has(r, "com.apple.developer.kernel.increased-memory-limit: no / yes\n"));
    CHECK(has(r, "com.apple.developer.kernel.extended-virtual-addressing: not readable / not readable\n"));
}

static void test_extract() {
    const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict><key>Entitlements</key><dict>"
                            "<key>get-task-allow</key><true/></dict></dict></plist>";
    const std::string cms_head = std::string("\x30\x82\x0a\x4b\x06\x09\x2a\x86\x48\x86\xf7\x0d\x01\x07\x02", 15) + std::string(8, '\0');
    const std::string cms_tail = std::string("\xa0\x82\x05\x00\x30\x82", 6) + std::string(40, '\xff');
    CHECK(extract_plist_xml(cms_head + xml + cms_tail) == xml);
    CHECK(extract_plist_xml(xml) == xml);
    CHECK(extract_plist_xml("").empty());
    CHECK(extract_plist_xml(cms_head + cms_tail).empty());
    CHECK(extract_plist_xml("</plist> then <?xml but no end").empty());           // the end comes before the start
    CHECK(extract_plist_xml("<?xml version=\"1.0\"?><plist><dict>").empty());     // truncated
    // Two plists in one blob: from the first start to the last end.
    CHECK(extract_plist_xml("x<?xml a?><plist></plist>y<?xml b?><plist></plist>z") == "<?xml a?><plist></plist>y<?xml b?><plist></plist>");
}

int main() {
    test_keys();
    test_rows();
    test_report();
    test_extract();
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
