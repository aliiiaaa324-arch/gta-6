#pragma once

#include <cstddef>

#include <gta6rt/isa.h>

namespace rt::d3d12_vulkan {

// The module's guest-facing export table (d3d12_xs.dll), the one gta6rt_d3d12_vulkan_register hands to shims_core.
void* find_export(const char* dll, const char* name);
// The arm64 frame adapter of an export (nullptr on x86_64, or when the row has none): what gta6rt_d3d12_vulkan_register hands
// to shims_core as a CODE_FRAME export there.
gta6rt_frame_handler find_frame(const char* dll, const char* name);
std::size_t export_count();

}  // namespace rt::d3d12_vulkan
