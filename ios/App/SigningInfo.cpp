#include "SigningInfo.h"

namespace via::app {

namespace {

const char* tri_name(Tri t) {
    switch (t) {
        case Tri::Yes: return "yes";
        case Tri::No: return "no";
        case Tri::Unknown: break;
    }
    return "not readable";
}

const EntitlementFact* find(const std::vector<EntitlementFact>& facts, const std::string& key) {
    for (const EntitlementFact& f : facts)
        if (f.key == key) return &f;
    return nullptr;
}

struct Text {
    const char* yes;
    const char* no;
};

Text text_for(const std::string& key) {
    if (key == "get-task-allow")
        return {"A JIT-enabling tool can attach to this app.",
                "JIT-enabling tools attach a debugger, which iOS only allows for an app signed with get-task-allow (a development "
                "signature). Without it the engine cannot get executable memory."};
    if (key == "com.apple.developer.kernel.increased-memory-limit")
        return {"iOS gives this app a higher memory limit than the default.",
                "The app runs with iOS's default memory limit, far below what the title held on a Mac. Sign with a profile that has "
                "the Increased Memory Limit capability (an App ID capability; a paid developer account)."};
    if (key == "com.apple.developer.kernel.extended-virtual-addressing")
        return {"The app may reserve address space beyond the default.",
                "The engine reserves large address ranges for the title's memory; without this the reservation may fail (the "
                "Memory and JIT checks show how much this app can reserve)."};
    return {"", ""};
}

std::string short_name(const std::string& key) {
    const std::string prefix = "com.apple.developer.kernel.";
    return key.compare(0, prefix.size(), prefix) == 0 ? key.substr(prefix.size()) : key;
}

}  // namespace

const std::vector<std::string>& wanted_entitlements() {
    static const std::vector<std::string> keys = {
        "get-task-allow",
        "com.apple.developer.kernel.increased-memory-limit",
        "com.apple.developer.kernel.extended-virtual-addressing",
    };
    return keys;
}

std::vector<SigningRow> evaluate_signing(const std::vector<EntitlementFact>& facts, bool simulator) {
    std::vector<SigningRow> rows;
    for (const std::string& key : wanted_entitlements()) {
        const EntitlementFact* f = find(facts, key);
        const Tri sig = f ? f->signature : Tri::Unknown;
        const Tri prof = f ? f->profile : Tri::Unknown;
        const Text text = text_for(key);

        SigningRow r;
        r.key = key;
        Tri verdict = Tri::Unknown;
        std::string source;
        if (sig != Tri::Unknown) {
            verdict = sig;
            source = "the app's signature";
        } else if (prof != Tri::Unknown) {
            verdict = prof;
            source = "the embedded provisioning profile (the app's own signature could not be read)";
        }
        r.title = short_name(key) + ": " + (verdict == Tri::Unknown ? "not readable" : tri_name(verdict));
        switch (verdict) {
            case Tri::Yes:
                r.level = Level::Ok;
                r.detail = std::string(text.yes) + " Read from " + source + ".";
                break;
            case Tri::No:
                r.level = Level::Warn;
                r.detail = std::string(text.no) + " Read from " + source + ".";
                if (sig == Tri::No && prof == Tri::Yes)
                    r.detail += " The profile allows it, but the signing tool left it out of the app's signature.";
                break;
            case Tri::Unknown:
                r.level = Level::Info;
                r.detail = simulator ? "The Simulator signs the app without a provisioning profile, so there is nothing to read."
                                     : "Neither the app's signature nor an embedded provisioning profile could be read on this device.";
                break;
        }
        rows.push_back(std::move(r));
    }
    return rows;
}

std::string format_signing_report(const std::vector<EntitlementFact>& facts) {
    std::string out = "entitlements (the app's signature / the embedded profile)\n";
    for (const std::string& key : wanted_entitlements()) {
        const EntitlementFact* f = find(facts, key);
        out += "  " + key + ": " + tri_name(f ? f->signature : Tri::Unknown) + " / " + tri_name(f ? f->profile : Tri::Unknown) + "\n";
    }
    return out;
}

std::string extract_plist_xml(const std::string& blob) {
    const size_t a = blob.find("<?xml");
    if (a == std::string::npos) return {};
    static const char kEnd[] = "</plist>";
    const size_t b = blob.rfind(kEnd);
    if (b == std::string::npos || b < a) return {};
    return blob.substr(a, b + sizeof kEnd - 1 - a);
}

}  // namespace via::app
