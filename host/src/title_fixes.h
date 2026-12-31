#pragma once
#include <cstdint>
#include <string>

namespace host::title {

// Before any code of the title (build 1.0.2.1, mapped at exe_base) runs: repairs five faults of its own, puts its graphics settings and the
// numbers of its world under GTA6RT_TITLE_GRAPHICS (title_graphics.h), and lets it use GTA6RT_TITLE_STREAM_MIB of memory for streamed
// textures and models at a time. GTA6RT_TITLE_LINES (720, 936 or 1080) and GTA6RT_TITLE_MENU_LINES are the sizes of the two pictures it
// shows, of the world and of the menus. GTA6RT_TITLE_FIXES=off leaves the faults in. Its own values are kept in state_dir.
void install_fixes(std::uint64_t exe_base, const std::string& state_dir);

}  // namespace host::title

// Another choice of graphics settings, for the running title too: "lightest;people=few", "game" and the like.
extern "C" void gta6rt_title_graphics_set(const char* choice);
// The phone is hot: at least so many steps lighter (with "lighter=on"), however fast the scene runs.
extern "C" void gta6rt_title_least_step(int step);
// The size the title draws its world in, before it is enlarged; 0 while it has not said.
extern "C" void gta6rt_title_drawn_size(int* width, int* height);
