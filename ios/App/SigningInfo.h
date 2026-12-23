#pragma once

// Which entitlements this install really has.
//
// The port asks for three (ios/App/Entitlements.plist). A signing tool re-signs the IPA with the user's own certificate and profile,
// and it can leave an entitlement out (a free account cannot grant the memory ones). The title then runs with iOS's default memory
// limit, or a debugger cannot attach for JIT, and nothing in the app says why. This module turns two readings of each entitlement
// into rows for the app's pages: the running app's own code signature (what iOS enforces), and the embedded provisioning profile (what
// the profile allows). The readings themselves are made by VIaDeviceInfo; everything else is here and tested on a host.
//
// Plain C++, no Foundation: tests/signing_info_test.cpp runs on Linux and macOS as well.

#include <string>
#include <vector>

namespace via::app {

enum class Tri { Yes, No, Unknown };

struct EntitlementFact {
    std::string key;
    Tri signature = Tri::Unknown;  // asked of the running process
    Tri profile = Tri::Unknown;    // listed by embedded.mobileprovision
};

enum class Level { Ok, Warn, Info };

struct SigningRow {
    std::string key;
    std::string title;  // "get-task-allow: yes"
    Level level = Level::Info;
    std::string detail;
};

// The entitlements the port asks for, in the order the rows use.
const std::vector<std::string>& wanted_entitlements();

// One row per wanted entitlement, in order; a key without a fact counts as unknown. The signature decides when it could be read,
// else the profile does. `simulator`: the Simulator signs nothing with a profile, so an unknown answer is expected there.
std::vector<SigningRow> evaluate_signing(const std::vector<EntitlementFact>& facts, bool simulator);

// The signing section of the copied report: both readings of every wanted entitlement.
std::string format_signing_report(const std::vector<EntitlementFact>& facts);

// The XML plist inside a provisioning profile (a CMS envelope with the plist in the clear): from the first "<?xml" to the last
// "</plist>". Empty when the bytes hold no plist.
std::string extract_plist_xml(const std::string& blob);

}  // namespace via::app
