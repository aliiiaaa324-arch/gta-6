#pragma once

// What this phone's Vulkan driver (MoltenVK, bundled with the app) can do for the engine's D3D12-on-Vulkan layer.
//
// The layer (d3d12_vulkan) refuses a device that lacks some features and uses others when they are there. This module asks
// the driver, nothing is assumed: query_vulkan_driver() loads the dylib, creates a Vulkan instance, reads the first physical
// device and destroys the instance again; evaluate_gpu_caps() turns the answers into rows the details page shows and the
// copied report contains. The two halves are separate so that evaluate_gpu_caps() can be tested with hand-made answers.
//
// The checks mirror create_vulkan_device_standalone in d3d12_vulkan/shims/d3d12_vulkan_device.cpp and tools/ios/vk_caps.c
// (CI runs both against the same driver and compares the number of missing requirements).
//
// Plain C++ and POSIX (dlopen), no Foundation: tests/gpu_probe_test.cpp runs on Linux and macOS as well.

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "MemoryProbe.h"

namespace via::app {

struct GpuCaps {
    bool loaded = false;         // the driver answered and a physical device was read
    std::string error;           // why not, when !loaded (dlopen text, a Vulkan result, "no physical device")
    uint32_t instance_api = 0;   // VK_MAKE_API_VERSION packed
    uint32_t api_version = 0;    // the device's
    uint32_t driver_version = 0;
    uint32_t vendor_id = 0;
    int device_type = 0;         // VkPhysicalDeviceType
    std::string device_name;
    uint64_t device_local_bytes = 0;  // the largest device-local heap (shared with the CPU on an iPhone)
    uint32_t device_extension_count = 0;
    std::set<std::string> device_extensions;
    std::map<std::string, bool> features;  // by Vulkan feature name, for the features the checks read
};

// Loads `dylib_path`, creates and destroys an instance. Never throws; failures are in `error`.
GpuCaps query_vulkan_driver(const std::string& dylib_path);

// Rows in a fixed order: driver, device, gpu_heap, then six "need_*" rows (Refused when missing), then the "want_*" rows
// (Info either way: present or not available; want_bc and want_int64 say what follows from their absence, because the title does
// not run without them, but they stay Info so that missing_requirements() keeps matching tools/ios/vk_caps.c).
// With !caps.loaded the only row is "driver".
std::vector<ProbeRow> evaluate_gpu_caps(const GpuCaps& caps);

// How many "need_*" rows are Refused (0 when the layer can run on this driver; also 0 when the driver did not load, which
// the "driver" row reports).
int missing_requirements(const std::vector<ProbeRow>& rows);

// The GPU section of the copied report: one line per row, "missing" for a required row that is Refused.
std::string format_gpu_report(const std::vector<ProbeRow>& rows);

// The names of the features read for the checks, in the order the rows use them (for tests and for the query).
const std::vector<std::string>& gpu_feature_names();

}  // namespace via::app
