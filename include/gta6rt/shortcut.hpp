#pragma once
// Where the renderer saves time by leaving out what it knows already, each of these ways has a switch of its own. LEONIDA_SHORTCUTS=0 switches
// all of them off that are not named themselves (in the app: Shortcuts), for a phone on which something is drawn wrong or the game ends.

#include <cstdlib>
#include <cstring>

namespace gta6rt {

// Whether the way with the switch `own` is on. To be asked once.
inline bool shortcut(const char* own) {
    const char* v = std::getenv(own);
    if (!v || !*v) v = std::getenv("LEONIDA_SHORTCUTS");
    return !v || std::strcmp(v, "0") != 0;
}

}  // namespace gta6rt
