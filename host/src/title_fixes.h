#pragma once
#include <cstdint>
#include <string>

namespace host::title {

// Before any code of the title (build 1.0.2.1, mapped at exe_base) runs: repairs five faults of its own, and puts its graphics settings
// under GTA6RT_TITLE_GRAPHICS (title_graphics.h). GTA6RT_TITLE_FIXES=off leaves the faults in. Its own values are kept in state_dir.
void install_fixes(std::uint64_t exe_base, const std::string& state_dir);

}  // namespace host::title

// Another choice of graphics settings, for the running title too: "lightest", "light", "game" or key=value pairs.
extern "C" void gta6rt_title_graphics_set(const char* choice);
