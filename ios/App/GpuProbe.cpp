#include "GpuProbe.h"

#include "AppName.h"
#include <dlfcn.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

namespace via::app {

namespace {

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

std::string version_text(uint32_t v) { return fmt("%u.%u.%u", VK_VERSION_MAJOR(v), VK_VERSION_MINOR(v), VK_VERSION_PATCH(v)); }

bool has_ext(const std::vector<VkExtensionProperties>& e, const char* name) {
    for (const auto& x : e)
        if (!std::strcmp(x.extensionName, name)) return true;
    return false;
}

}  // namespace

const std::vector<std::string>& gpu_feature_names() {
    static const std::vector<std::string> names = {
        // Vulkan 1.2
        "timelineSemaphore", "bufferDeviceAddress", "runtimeDescriptorArray", "descriptorBindingSampledImageUpdateAfterBind",
        "descriptorBindingStorageImageUpdateAfterBind", "descriptorBindingStorageBufferUpdateAfterBind",
        "descriptorBindingPartiallyBound", "drawIndirectCount", "separateDepthStencilLayouts", "storageBuffer8BitAccess",
        "shaderOutputLayer", "shaderOutputViewportIndex", "samplerMirrorClampToEdge", "samplerFilterMinmax", "shaderFloat16",
        // Vulkan 1.3 (or the matching extension)
        "dynamicRendering", "synchronization2",
        // core features
        "shaderSampledImageArrayDynamicIndexing", "shaderStorageImageArrayDynamicIndexing", "independentBlend", "dualSrcBlend",
        "geometryShader", "tessellationShader", "depthClamp", "depthBiasClamp", "fillModeNonSolid", "logicOp",
        "samplerAnisotropy", "multiDrawIndirect",
        // what the layer reads from the chosen device and passes on, and what the translated shaders declare (Int64)
        "textureCompressionBC", "shaderInt64", "shaderFloat64", "shaderStorageImageExtendedFormats", "shaderImageGatherExtended",
        "shaderClipDistance", "shaderCullDistance", "fragmentStoresAndAtomics", "vertexPipelineStoresAndAtomics", "sparseBinding",
        "sparseResidencyImage2D", "occlusionQueryPrecise", "pipelineStatisticsQuery", "drawIndirectFirstInstance",
        // Vulkan 1.1 and 1.2
        "shaderDrawParameters", "shaderBufferInt64Atomics"};
    return names;
}

GpuCaps query_vulkan_driver(const std::string& dylib_path) {
    GpuCaps c;
    void* lib = dlopen(dylib_path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        const char* e = dlerror();
        c.error = std::string("dlopen failed: ") + (e ? e : "unknown");
        return c;
    }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    if (!gipa) {
        c.error = "the driver has no vkGetInstanceProcAddr";
        return c;
    }
    auto enum_version = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(gipa(nullptr, "vkEnumerateInstanceVersion"));
    auto enum_inst_exts =
        reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
    auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!enum_inst_exts || !create_instance) {
        c.error = "the driver lacks vkCreateInstance / vkEnumerateInstanceExtensionProperties";
        return c;
    }
    uint32_t inst_version = VK_API_VERSION_1_0;
    if (enum_version) enum_version(&inst_version);
    c.instance_api = inst_version;

    uint32_t n = 0;
    enum_inst_exts(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> ie(n);
    enum_inst_exts(nullptr, &n, ie.data());
    ie.resize(n);
    std::vector<const char*> inst_exts;
    VkInstanceCreateFlags flags = 0;
    if (has_ext(ie, "VK_KHR_portability_enumeration")) {
        inst_exts.push_back("VK_KHR_portability_enumeration");
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    if (has_ext(ie, "VK_KHR_get_physical_device_properties2")) inst_exts.push_back("VK_KHR_get_physical_device_properties2");

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = VIA_APP_NAME " GPU probe";
    app.apiVersion = inst_version >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : inst_version;
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.flags = flags;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = static_cast<uint32_t>(inst_exts.size());
    ici.ppEnabledExtensionNames = inst_exts.data();
    VkInstance instance = VK_NULL_HANDLE;
    const VkResult r = create_instance(&ici, nullptr, &instance);
    if (r != VK_SUCCESS) {
        c.error = fmt("vkCreateInstance failed (VkResult %d)", static_cast<int>(r));
        return c;
    }
    auto destroy_instance = reinterpret_cast<PFN_vkDestroyInstance>(gipa(instance, "vkDestroyInstance"));
    auto enum_pd = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(instance, "vkEnumeratePhysicalDevices"));
    auto get_props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(instance, "vkGetPhysicalDeviceProperties"));
    auto get_feats2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(instance, "vkGetPhysicalDeviceFeatures2"));
    auto get_mem = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(instance, "vkGetPhysicalDeviceMemoryProperties"));
    auto enum_dev_exts =
        reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(gipa(instance, "vkEnumerateDeviceExtensionProperties"));
    auto finish = [&](const std::string& err) {
        if (!err.empty()) c.error = err;
        if (destroy_instance) destroy_instance(instance, nullptr);
        return c;
    };
    if (!enum_pd || !get_props || !get_mem || !enum_dev_exts) return finish("the driver lacks physical-device queries");
    uint32_t pd_count = 0;
    enum_pd(instance, &pd_count, nullptr);
    if (!pd_count) return finish("the driver reports no physical device");
    std::vector<VkPhysicalDevice> pds(pd_count);
    enum_pd(instance, &pd_count, pds.data());
    const VkPhysicalDevice pd = pds[0];

    VkPhysicalDeviceProperties props;
    get_props(pd, &props);
    c.device_name = props.deviceName;
    c.api_version = props.apiVersion;
    c.driver_version = props.driverVersion;
    c.vendor_id = props.vendorID;
    c.device_type = static_cast<int>(props.deviceType);

    VkPhysicalDeviceMemoryProperties mem;
    get_mem(pd, &mem);
    for (uint32_t i = 0; i < mem.memoryHeapCount; ++i)
        if ((mem.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && mem.memoryHeaps[i].size > c.device_local_bytes)
            c.device_local_bytes = mem.memoryHeaps[i].size;

    uint32_t de_count = 0;
    enum_dev_exts(pd, nullptr, &de_count, nullptr);
    std::vector<VkExtensionProperties> de(de_count);
    enum_dev_exts(pd, nullptr, &de_count, de.data());
    de.resize(de_count);
    c.device_extension_count = de_count;
    for (const auto& e : de) c.device_extensions.insert(e.extensionName);

    VkPhysicalDeviceVulkan11Features f11{};
    f11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
    VkPhysicalDeviceVulkan12Features f12{};
    f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceVulkan13Features f13{};
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    VkPhysicalDeviceFeatures2 f2{};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    const bool core13 = props.apiVersion >= VK_API_VERSION_1_3;
    f11.pNext = &f12;
    if (core13) f12.pNext = &f13;
    f2.pNext = &f11;
    if (get_feats2) get_feats2(pd, &f2);
    const VkPhysicalDeviceFeatures& f = f2.features;

    auto& m = c.features;
    m["timelineSemaphore"] = f12.timelineSemaphore;
    m["bufferDeviceAddress"] = f12.bufferDeviceAddress;
    m["runtimeDescriptorArray"] = f12.runtimeDescriptorArray;
    m["descriptorBindingSampledImageUpdateAfterBind"] = f12.descriptorBindingSampledImageUpdateAfterBind;
    m["descriptorBindingStorageImageUpdateAfterBind"] = f12.descriptorBindingStorageImageUpdateAfterBind;
    m["descriptorBindingStorageBufferUpdateAfterBind"] = f12.descriptorBindingStorageBufferUpdateAfterBind;
    m["descriptorBindingPartiallyBound"] = f12.descriptorBindingPartiallyBound;
    m["drawIndirectCount"] = f12.drawIndirectCount;
    m["separateDepthStencilLayouts"] = f12.separateDepthStencilLayouts;
    m["storageBuffer8BitAccess"] = f12.storageBuffer8BitAccess;
    m["shaderOutputLayer"] = f12.shaderOutputLayer;
    m["shaderOutputViewportIndex"] = f12.shaderOutputViewportIndex;
    m["samplerMirrorClampToEdge"] = f12.samplerMirrorClampToEdge;
    m["samplerFilterMinmax"] = f12.samplerFilterMinmax;
    m["shaderFloat16"] = f12.shaderFloat16;
    m["dynamicRendering"] = core13 ? f13.dynamicRendering : c.device_extensions.count("VK_KHR_dynamic_rendering") != 0;
    m["synchronization2"] = core13 ? f13.synchronization2 : c.device_extensions.count("VK_KHR_synchronization2") != 0;
    m["shaderSampledImageArrayDynamicIndexing"] = f.shaderSampledImageArrayDynamicIndexing;
    m["shaderStorageImageArrayDynamicIndexing"] = f.shaderStorageImageArrayDynamicIndexing;
    m["independentBlend"] = f.independentBlend;
    m["dualSrcBlend"] = f.dualSrcBlend;
    m["geometryShader"] = f.geometryShader;
    m["tessellationShader"] = f.tessellationShader;
    m["depthClamp"] = f.depthClamp;
    m["depthBiasClamp"] = f.depthBiasClamp;
    m["fillModeNonSolid"] = f.fillModeNonSolid;
    m["logicOp"] = f.logicOp;
    m["samplerAnisotropy"] = f.samplerAnisotropy;
    m["multiDrawIndirect"] = f.multiDrawIndirect;
    m["textureCompressionBC"] = f.textureCompressionBC;
    m["shaderInt64"] = f.shaderInt64;
    m["shaderFloat64"] = f.shaderFloat64;
    m["shaderStorageImageExtendedFormats"] = f.shaderStorageImageExtendedFormats;
    m["shaderImageGatherExtended"] = f.shaderImageGatherExtended;
    m["shaderClipDistance"] = f.shaderClipDistance;
    m["shaderCullDistance"] = f.shaderCullDistance;
    m["fragmentStoresAndAtomics"] = f.fragmentStoresAndAtomics;
    m["vertexPipelineStoresAndAtomics"] = f.vertexPipelineStoresAndAtomics;
    m["sparseBinding"] = f.sparseBinding;
    m["sparseResidencyImage2D"] = f.sparseResidencyImage2D;
    m["occlusionQueryPrecise"] = f.occlusionQueryPrecise;
    m["pipelineStatisticsQuery"] = f.pipelineStatisticsQuery;
    m["drawIndirectFirstInstance"] = f.drawIndirectFirstInstance;
    m["shaderDrawParameters"] = f11.shaderDrawParameters;
    m["shaderBufferInt64Atomics"] = f12.shaderBufferInt64Atomics;
    c.loaded = true;
    return finish("");
}

std::vector<ProbeRow> evaluate_gpu_caps(const GpuCaps& c) {
    std::vector<ProbeRow> rows;
    if (!c.loaded) {
        rows.push_back({"driver", "Vulkan driver", ProbeStatus::Refused, c.error.empty() ? "not loaded" : c.error});
        return rows;
    }
    auto feat = [&](const char* name) {
        const auto it = c.features.find(name);
        return it != c.features.end() && it->second;
    };
    auto ext = [&](const char* name) { return c.device_extensions.count(name) != 0; };
    const bool core13 = c.api_version >= VK_API_VERSION_1_3;
    rows.push_back({"driver", "Vulkan driver", ProbeStatus::Ok,
                    fmt("instance API %s, %u device extensions", version_text(c.instance_api).c_str(), c.device_extension_count)});
    rows.push_back({"device", "GPU as the driver names it", ProbeStatus::Info,
                    fmt("%s, Vulkan %s, driver 0x%x, vendor 0x%x, type %d", c.device_name.c_str(), version_text(c.api_version).c_str(),
                        c.driver_version, c.vendor_id, c.device_type)});
    rows.push_back({"gpu_heap", "GPU memory the driver offers", ProbeStatus::Info,
                    fmt("%.2f GiB device-local (on an iPhone this is the same memory the CPU uses)",
                        static_cast<double>(c.device_local_bytes) / (1024.0 * 1024.0 * 1024.0))});

    struct Need {
        const char* key;
        const char* title;
        bool ok;
        const char* why;
    };
    const Need needs[] = {
        {"need_api12", "Vulkan 1.2 or newer", c.api_version >= VK_API_VERSION_1_2, "the layer refuses older devices"},
        {"need_dynamic_rendering", "dynamicRendering", feat("dynamicRendering"), "render passes are recorded without render-pass objects"},
        {"need_synchronization2", "synchronization2", feat("synchronization2"), "barriers use the 1.3 form"},
        {"need_timeline", "timelineSemaphore", feat("timelineSemaphore"), "D3D12 fences map to timeline semaphores"},
        {"need_bda", "bufferDeviceAddress", feat("bufferDeviceAddress"), "GPU virtual addresses of buffers"},
        {"need_bindless", "Bindless descriptors (runtimeDescriptorArray + update-after-bind)",
         feat("runtimeDescriptorArray") && feat("shaderSampledImageArrayDynamicIndexing") &&
             feat("shaderStorageImageArrayDynamicIndexing") && feat("descriptorBindingSampledImageUpdateAfterBind") &&
             feat("descriptorBindingStorageImageUpdateAfterBind") && feat("descriptorBindingStorageBufferUpdateAfterBind"),
         "descriptor indexing the bindless set needs is missing"},
    };
    for (const Need& n : needs)
        rows.push_back({n.key, n.title, n.ok ? ProbeStatus::Ok : ProbeStatus::Refused, n.ok ? "available" : n.why});

    // Info rows: they never change the count of missing requirements (CI compares that count with tools/ios/vk_caps.c). The first two
    // are the ones whose absence would stop the title all the same, so they say what follows from it instead of "optional".
    struct Want {
        const char* key;
        const char* title;
        bool ok;
        const char* missing = "not available (optional)";
    };
    const Want wants[] = {
        {"want_bc", "textureCompressionBC (the title's textures are BC1 to BC7)", feat("textureCompressionBC"),
         "not available: the layer has no other path for BC textures, so the title's textures cannot be created"},
        {"want_int64", "shaderInt64", feat("shaderInt64"),
         "not available: the layer warns that the translated shaders, which all declare Int64, will not load"},
        {"want_int64_atomics", "shaderBufferInt64Atomics", feat("shaderBufferInt64Atomics")},
        {"want_draw_parameters", "shaderDrawParameters", feat("shaderDrawParameters")},
        {"want_float64", "shaderFloat64", feat("shaderFloat64")},
        {"want_extended_formats", "shaderStorageImageExtendedFormats", feat("shaderStorageImageExtendedFormats")},
        {"want_gather_extended", "shaderImageGatherExtended", feat("shaderImageGatherExtended")},
        {"want_clip_cull", "shaderClipDistance and shaderCullDistance", feat("shaderClipDistance") && feat("shaderCullDistance")},
        {"want_stores_and_atomics", "fragmentStoresAndAtomics and vertexPipelineStoresAndAtomics",
         feat("fragmentStoresAndAtomics") && feat("vertexPipelineStoresAndAtomics")},
        {"want_sparse", "sparseBinding and sparseResidencyImage2D (D3D12 reserved resources)",
         feat("sparseBinding") && feat("sparseResidencyImage2D")},
        {"want_occlusion_precise", "occlusionQueryPrecise", feat("occlusionQueryPrecise")},
        {"want_pipeline_statistics", "pipelineStatisticsQuery", feat("pipelineStatisticsQuery")},
        {"want_draw_indirect_first_instance", "drawIndirectFirstInstance", feat("drawIndirectFirstInstance")},
        {"want_partially_bound", "descriptorBindingPartiallyBound", feat("descriptorBindingPartiallyBound")},
        {"want_draw_indirect_count", "drawIndirectCount", feat("drawIndirectCount")},
        {"want_separate_depth_stencil", "separateDepthStencilLayouts", feat("separateDepthStencilLayouts")},
        {"want_storage8", "storageBuffer8BitAccess", feat("storageBuffer8BitAccess")},
        {"want_output_layer", "shaderOutputLayer", feat("shaderOutputLayer")},
        {"want_output_viewport", "shaderOutputViewportIndex", feat("shaderOutputViewportIndex")},
        {"want_mirror_clamp", "samplerMirrorClampToEdge", feat("samplerMirrorClampToEdge")},
        {"want_filter_minmax", "samplerFilterMinmax", feat("samplerFilterMinmax")},
        {"want_float16", "shaderFloat16", feat("shaderFloat16")},
        {"want_independent_blend", "independentBlend", feat("independentBlend")},
        {"want_dual_src_blend", "dualSrcBlend", feat("dualSrcBlend")},
        {"want_geometry", "geometryShader", feat("geometryShader")},
        {"want_tessellation", "tessellationShader", feat("tessellationShader")},
        {"want_depth_clamp", "depthClamp", feat("depthClamp")},
        {"want_depth_bias_clamp", "depthBiasClamp", feat("depthBiasClamp")},
        {"want_fill_mode_non_solid", "fillModeNonSolid", feat("fillModeNonSolid")},
        {"want_logic_op", "logicOp", feat("logicOp")},
        {"want_anisotropy", "samplerAnisotropy", feat("samplerAnisotropy")},
        {"want_multi_draw_indirect", "multiDrawIndirect", feat("multiDrawIndirect")},
        {"want_ext_dyn_state", "VK_EXT_extended_dynamic_state (or core 1.3)", core13 || ext("VK_EXT_extended_dynamic_state")},
        {"want_ext_external_memory_host", "VK_EXT_external_memory_host", ext("VK_EXT_external_memory_host")},
        {"want_ext_host_image_copy", "VK_EXT_host_image_copy", ext("VK_EXT_host_image_copy")},
        {"want_ext_mesh_shader", "VK_EXT_mesh_shader", ext("VK_EXT_mesh_shader")},
        {"want_ext_memory_budget", "VK_EXT_memory_budget", ext("VK_EXT_memory_budget")},
        {"want_ext_image_view_min_lod", "VK_EXT_image_view_min_lod", ext("VK_EXT_image_view_min_lod")},
        {"want_ext_custom_border_color", "VK_EXT_custom_border_color", ext("VK_EXT_custom_border_color")},
        {"want_ext_fragment_shader_interlock", "VK_EXT_fragment_shader_interlock", ext("VK_EXT_fragment_shader_interlock")},
        {"want_khr_fragment_shading_rate", "VK_KHR_fragment_shading_rate", ext("VK_KHR_fragment_shading_rate")},
        {"want_khr_maintenance5", "VK_KHR_maintenance5", ext("VK_KHR_maintenance5")},
    };
    for (const Want& w : wants) rows.push_back({w.key, w.title, ProbeStatus::Info, w.ok ? "available" : w.missing});
    return rows;
}

std::string format_gpu_report(const std::vector<ProbeRow>& rows) {
    std::string out = "GPU checks (asked of the Vulkan driver)\n";
    for (const auto& r : rows) {
        const char* tag = r.status == ProbeStatus::Ok ? "ok     " : r.status == ProbeStatus::Refused ? "missing" : "info   ";
        out += "  [" + std::string(tag) + "] " + r.title + ": " + r.detail + "\n";
    }
    return out;
}

int missing_requirements(const std::vector<ProbeRow>& rows) {
    int n = 0;
    for (const auto& r : rows)
        if (r.key.rfind("need_", 0) == 0 && r.status == ProbeStatus::Refused) ++n;
    return n;
}

}  // namespace via::app
