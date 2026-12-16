// vk_caps: loads a Vulkan driver dylib by path (MoltenVK on iOS) and prints what the GPU layer
// (d3d12_vulkan) needs from it. Nothing is faked: every line is a value the driver returned.
//
//   vk_caps /path/to/libMoltenVK.dylib
//
// Exit status: 0 = driver loaded and an instance + physical device were created,
//              1 = dylib could not be opened, 2 = no instance/device.
// The "NEED" lines mirror the checks in d3d12_vulkan/shims/d3d12_vulkan_device.cpp
// (create_vulkan_device_standalone) and d3d12_vulkan/src/vulkan13_features.h.
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

static int g_missing = 0;

static void need(const char* name, int ok, const char* why) {
    printf("NEED %-46s %s%s%s\n", name, ok ? "yes" : "NO ", ok ? "" : "  <- ", ok ? "" : why);
    if (!ok) ++g_missing;
}

static void want(const char* name, int ok) { printf("WANT %-46s %s\n", name, ok ? "yes" : "no"); }

static int has_ext(const VkExtensionProperties* e, uint32_t n, const char* name) {
    for (uint32_t i = 0; i < n; ++i)
        if (!strcmp(e[i].extensionName, name)) return 1;
    return 0;
}

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "libMoltenVK.dylib";
    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        printf("dlopen(%s) failed: %s\n", path, dlerror());
        return 1;
    }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    if (!gipa) {
        printf("no vkGetInstanceProcAddr in %s\n", path);
        return 1;
    }
    printf("driver: %s\n", path);

    PFN_vkEnumerateInstanceVersion enum_version =
        (PFN_vkEnumerateInstanceVersion)gipa(NULL, "vkEnumerateInstanceVersion");
    uint32_t inst_version = VK_API_VERSION_1_0;
    if (enum_version) enum_version(&inst_version);
    printf("instance api: %u.%u.%u\n", VK_VERSION_MAJOR(inst_version), VK_VERSION_MINOR(inst_version),
           VK_VERSION_PATCH(inst_version));

    PFN_vkEnumerateInstanceExtensionProperties enum_inst_exts =
        (PFN_vkEnumerateInstanceExtensionProperties)gipa(NULL, "vkEnumerateInstanceExtensionProperties");
    PFN_vkCreateInstance create_instance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!enum_inst_exts || !create_instance) {
        printf("driver lacks vkCreateInstance / vkEnumerateInstanceExtensionProperties\n");
        return 2;
    }
    uint32_t ie_count = 0;
    enum_inst_exts(NULL, &ie_count, NULL);
    VkExtensionProperties* ie = (VkExtensionProperties*)calloc(ie_count ? ie_count : 1, sizeof *ie);
    enum_inst_exts(NULL, &ie_count, ie);
    printf("instance extensions: %u\n", ie_count);

    const char* inst_exts[4];
    uint32_t n_inst_exts = 0;
    VkInstanceCreateFlags flags = 0;
    if (has_ext(ie, ie_count, "VK_KHR_portability_enumeration")) {
        inst_exts[n_inst_exts++] = "VK_KHR_portability_enumeration";
        flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    if (has_ext(ie, ie_count, "VK_KHR_get_physical_device_properties2"))
        inst_exts[n_inst_exts++] = "VK_KHR_get_physical_device_properties2";
    if (has_ext(ie, ie_count, "VK_KHR_surface")) inst_exts[n_inst_exts++] = "VK_KHR_surface";
    if (has_ext(ie, ie_count, "VK_EXT_metal_surface")) inst_exts[n_inst_exts++] = "VK_EXT_metal_surface";

    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "vk_caps";
    app.apiVersion = inst_version >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : inst_version;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.flags = flags;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = n_inst_exts;
    ici.ppEnabledExtensionNames = inst_exts;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult r = create_instance(&ici, NULL, &instance);
    if (r != VK_SUCCESS) {
        printf("vkCreateInstance failed: %d\n", (int)r);
        return 2;
    }
    PFN_vkEnumeratePhysicalDevices enum_pd =
        (PFN_vkEnumeratePhysicalDevices)gipa(instance, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties get_props =
        (PFN_vkGetPhysicalDeviceProperties)gipa(instance, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceFeatures2 get_feats2 =
        (PFN_vkGetPhysicalDeviceFeatures2)gipa(instance, "vkGetPhysicalDeviceFeatures2");
    PFN_vkGetPhysicalDeviceMemoryProperties get_mem =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(instance, "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkEnumerateDeviceExtensionProperties enum_dev_exts =
        (PFN_vkEnumerateDeviceExtensionProperties)gipa(instance, "vkEnumerateDeviceExtensionProperties");
    uint32_t pd_count = 0;
    enum_pd(instance, &pd_count, NULL);
    printf("physical devices: %u\n", pd_count);
    if (!pd_count) return 2;
    VkPhysicalDevice* pds = (VkPhysicalDevice*)calloc(pd_count, sizeof *pds);
    enum_pd(instance, &pd_count, pds);
    VkPhysicalDevice pd = pds[0];

    VkPhysicalDeviceProperties props;
    get_props(pd, &props);
    printf("device: %s\n", props.deviceName);
    printf("device api: %u.%u.%u  driver: 0x%x  vendor: 0x%x  type: %d\n", VK_VERSION_MAJOR(props.apiVersion),
           VK_VERSION_MINOR(props.apiVersion), VK_VERSION_PATCH(props.apiVersion), props.driverVersion,
           props.vendorID, (int)props.deviceType);
    printf("maxBoundDescriptorSets: %u  maxPerStageDescriptorSamplers: %u  maxStorageBufferRange: %u\n",
           props.limits.maxBoundDescriptorSets, props.limits.maxPerStageDescriptorSamplers,
           props.limits.maxStorageBufferRange);
    printf("maxImageDimension2D: %u  maxFramebufferWidth: %u  maxColorAttachments: %u  maxVertexInputAttributes: %u\n",
           props.limits.maxImageDimension2D, props.limits.maxFramebufferWidth, props.limits.maxColorAttachments,
           props.limits.maxVertexInputAttributes);

    VkPhysicalDeviceMemoryProperties mem;
    get_mem(pd, &mem);
    for (uint32_t i = 0; i < mem.memoryHeapCount; ++i)
        printf("heap %u: %llu MiB%s\n", i, (unsigned long long)(mem.memoryHeaps[i].size >> 20),
               (mem.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) ? " device-local" : "");

    uint32_t de_count = 0;
    enum_dev_exts(pd, NULL, &de_count, NULL);
    VkExtensionProperties* de = (VkExtensionProperties*)calloc(de_count ? de_count : 1, sizeof *de);
    enum_dev_exts(pd, NULL, &de_count, de);
    printf("device extensions: %u\n", de_count);

    VkPhysicalDeviceVulkan11Features f11 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
    VkPhysicalDeviceVulkan12Features f12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
    VkPhysicalDeviceVulkan13Features f13 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 f2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    f11.pNext = &f12;
    int core13 = props.apiVersion >= VK_API_VERSION_1_3;
    if (core13) f12.pNext = &f13;
    f2.pNext = &f11;
    if (get_feats2) get_feats2(pd, &f2);
    const VkPhysicalDeviceFeatures* f = &f2.features;

    int dyn_render = core13 ? f13.dynamicRendering : has_ext(de, de_count, "VK_KHR_dynamic_rendering");
    int sync2 = core13 ? f13.synchronization2 : has_ext(de, de_count, "VK_KHR_synchronization2");
    int bindless = f12.runtimeDescriptorArray && f->shaderSampledImageArrayDynamicIndexing &&
                   f->shaderStorageImageArrayDynamicIndexing && f12.descriptorBindingSampledImageUpdateAfterBind &&
                   f12.descriptorBindingStorageImageUpdateAfterBind && f12.descriptorBindingStorageBufferUpdateAfterBind;

    printf("-- required by d3d12_vulkan --\n");
    need("Vulkan 1.2 or newer", props.apiVersion >= VK_API_VERSION_1_2, "the layer refuses older devices");
    need("dynamicRendering (core 1.3 or VK_KHR_dynamic_rendering)", dyn_render, "vulkan13_features.h usable()");
    need("synchronization2 (core 1.3 or VK_KHR_synchronization2)", sync2, "vulkan13_features.h usable()");
    need("timelineSemaphore", f12.timelineSemaphore, "fences map to timeline semaphores");
    need("bufferDeviceAddress", f12.bufferDeviceAddress, "forced on by the device creation");
    need("bindless descriptor set (runtimeDescriptorArray + update-after-bind)", bindless,
         "the GPU lacks a descriptor-indexing feature the bindless set needs");
    printf("-- used when present --\n");
    want("descriptorBindingPartiallyBound", f12.descriptorBindingPartiallyBound);
    want("drawIndirectCount", f12.drawIndirectCount);
    want("separateDepthStencilLayouts", f12.separateDepthStencilLayouts);
    want("storageBuffer8BitAccess", f12.storageBuffer8BitAccess);
    want("shaderOutputLayer", f12.shaderOutputLayer);
    want("shaderOutputViewportIndex", f12.shaderOutputViewportIndex);
    want("samplerMirrorClampToEdge", f12.samplerMirrorClampToEdge);
    want("samplerFilterMinmax", f12.samplerFilterMinmax);
    want("shaderFloat16", f12.shaderFloat16);
    want("independentBlend", f->independentBlend);
    want("dualSrcBlend", f->dualSrcBlend);
    want("geometryShader", f->geometryShader);
    want("tessellationShader", f->tessellationShader);
    want("depthClamp", f->depthClamp);
    want("depthBiasClamp", f->depthBiasClamp);
    want("fillModeNonSolid", f->fillModeNonSolid);
    want("logicOp", f->logicOp);
    want("samplerAnisotropy", f->samplerAnisotropy);
    want("multiDrawIndirect", f->multiDrawIndirect);
    want("VK_EXT_extended_dynamic_state (or core 1.3)", core13 || has_ext(de, de_count, "VK_EXT_extended_dynamic_state"));
    want("VK_EXT_external_memory_host", has_ext(de, de_count, "VK_EXT_external_memory_host"));
    want("VK_EXT_host_image_copy", has_ext(de, de_count, "VK_EXT_host_image_copy"));
    want("VK_EXT_mesh_shader", has_ext(de, de_count, "VK_EXT_mesh_shader"));
    want("VK_EXT_memory_budget", has_ext(de, de_count, "VK_EXT_memory_budget"));
    want("VK_EXT_image_view_min_lod", has_ext(de, de_count, "VK_EXT_image_view_min_lod"));
    want("VK_EXT_custom_border_color", has_ext(de, de_count, "VK_EXT_custom_border_color"));
    want("VK_EXT_fragment_shader_interlock", has_ext(de, de_count, "VK_EXT_fragment_shader_interlock"));
    want("VK_KHR_fragment_shading_rate", has_ext(de, de_count, "VK_KHR_fragment_shading_rate"));
    want("VK_KHR_maintenance5", has_ext(de, de_count, "VK_KHR_maintenance5"));

    printf("RESULT: %d required item(s) missing\n", g_missing);
    return 0;
}
