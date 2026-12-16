#pragma once

// The adapter now lives in include/gta6rt/frame_adapter.hpp (shared with shims_gdk). This keeps the old names.
#include <gta6rt/frame_adapter.hpp>

namespace rt::shims::detail {
using ::gta6rt::frame::frame_handler;
using ::gta6rt::frame::frame_of;
}  // namespace rt::shims::detail
