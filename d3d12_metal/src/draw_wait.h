// Which draws hold the picture for a pipeline that is still compiling. Plain C++, checked by tests/draw_wait_test.cpp.
// GTA6RT_METAL_DRAW_WAIT: 1 (default) every draw; "once" all but those of the main picture; 0 none.
#pragma once

#include <cstdint>
#include <cstring>

namespace leonida {

enum class DrawWait { always, once, never };

inline DrawWait draw_wait_of(const char* v) {
    if (v && !std::strcmp(v, "0")) return DrawWait::never;
    return v && !std::strcmp(v, "once") ? DrawWait::once : DrawWait::always;
}

// The main picture's surfaces go into several colour targets at once, with a depth: these draws come again in the next frame, so one
// that is left out is missing for some frames and then there. Anything else (shadow maps, textures the title draws once and keeps)
// may never be drawn a second time.
inline bool draw_waits(DrawWait mode, std::uint32_t color_targets, bool depth) {
    if (mode == DrawWait::once) return color_targets < 3 || !depth;
    return mode == DrawWait::always;
}

}  // namespace leonida
