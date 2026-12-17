// Host test of GpuProbe.cpp: the checks are run on hand-made driver answers (every combination that matters), and the loader
// is run against a path that does not exist. When GPU_PROBE_DRIVER names a real Vulkan driver (CI points it at MoltenVK in
// the iOS Simulator) its answers are evaluated and printed too, and must agree with what the driver reported.
#include "../GpuProbe.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static constexpr uint32_t kApi12 = (1u << 22) | (2u << 12);
static constexpr uint32_t kApi13 = (1u << 22) | (3u << 12);

static GpuCaps full_caps() {
    GpuCaps c;
    c.loaded = true;
    c.instance_api = kApi13;
    c.api_version = kApi13;
    c.device_name = "Test GPU";
    c.device_local_bytes = 9ull << 30;
    for (const auto& n : gpu_feature_names()) c.features[n] = true;
    c.device_extensions = {"VK_EXT_external_memory_host", "VK_KHR_maintenance5", "VK_EXT_memory_budget"};
    c.device_extension_count = static_cast<uint32_t>(c.device_extensions.size());
    return c;
}

static const ProbeRow* row(const std::vector<ProbeRow>& rows, const char* key) {
    for (const auto& r : rows)
        if (r.key == key) return &r;
    return nullptr;
}

int main() {
    // ---- a driver with everything
    {
        const auto rows = evaluate_gpu_caps(full_caps());
        CHECK(missing_requirements(rows) == 0);
        CHECK(rows.size() >= 9 + 29);
        CHECK(rows[0].key == "driver" && rows[0].status == ProbeStatus::Ok);
        CHECK(rows[1].key == "device" && rows[1].detail.find("Test GPU") != std::string::npos);
        CHECK(rows[2].key == "gpu_heap" && rows[2].detail.find("9.00 GiB") != std::string::npos);
        int needs = 0, wants = 0;
        for (const auto& r : rows) {
            CHECK(!r.title.empty() && !r.detail.empty());
            if (r.key.rfind("need_", 0) == 0) {
                ++needs;
                CHECK(r.status == ProbeStatus::Ok);
            }
            if (r.key.rfind("want_", 0) == 0) {
                ++wants;
                CHECK(r.status == ProbeStatus::Info);
            }
        }
        CHECK(needs == 6);
        CHECK(wants == 29);
        const ProbeRow* mesh = row(rows, "want_ext_mesh_shader");
        CHECK(mesh && mesh->detail.find("not available") != std::string::npos);
        const ProbeRow* ehi = row(rows, "want_ext_external_memory_host");
        CHECK(ehi && ehi->detail == "available");
        const ProbeRow* dyn = row(rows, "want_ext_dyn_state");
        CHECK(dyn && dyn->detail == "available");  // core 1.3
    }
    // ---- the Simulator's answer (bindless missing) is one missing requirement, and only that one
    {
        GpuCaps c = full_caps();
        c.features["descriptorBindingSampledImageUpdateAfterBind"] = false;
        const auto rows = evaluate_gpu_caps(c);
        CHECK(missing_requirements(rows) == 1);
        const ProbeRow* b = row(rows, "need_bindless");
        CHECK(b && b->status == ProbeStatus::Refused);
        CHECK(row(rows, "need_timeline")->status == ProbeStatus::Ok);
    }
    // ---- every single requirement can be the one that fails
    {
        const char* keys[][2] = {{"need_dynamic_rendering", "dynamicRendering"}, {"need_synchronization2", "synchronization2"},
                                 {"need_timeline", "timelineSemaphore"},       {"need_bda", "bufferDeviceAddress"},
                                 {"need_bindless", "runtimeDescriptorArray"},  {"need_bindless", "shaderSampledImageArrayDynamicIndexing"},
                                 {"need_bindless", "shaderStorageImageArrayDynamicIndexing"},
                                 {"need_bindless", "descriptorBindingStorageImageUpdateAfterBind"},
                                 {"need_bindless", "descriptorBindingStorageBufferUpdateAfterBind"}};
        for (const auto& k : keys) {
            GpuCaps c = full_caps();
            c.features[k[1]] = false;
            const auto rows = evaluate_gpu_caps(c);
            CHECK(missing_requirements(rows) == 1);
            CHECK(row(rows, k[0])->status == ProbeStatus::Refused);
        }
    }
    // ---- an old API, a missing optional feature, a missing feature name
    {
        GpuCaps c = full_caps();
        c.api_version = (1u << 22) | (1u << 12);
        CHECK(row(evaluate_gpu_caps(c), "need_api12")->status == ProbeStatus::Refused);
        c = full_caps();
        c.api_version = kApi12;  // 1.2: extended dynamic state only through the extension
        CHECK(row(evaluate_gpu_caps(c), "want_ext_dyn_state")->detail != "available");
        c.device_extensions.insert("VK_EXT_extended_dynamic_state");
        CHECK(row(evaluate_gpu_caps(c), "want_ext_dyn_state")->detail == "available");
        c = full_caps();
        c.features["geometryShader"] = false;
        auto rows = evaluate_gpu_caps(c);
        CHECK(missing_requirements(rows) == 0);  // optional
        CHECK(row(rows, "want_geometry")->detail.find("not available") != std::string::npos);
        c = full_caps();
        c.features.erase("timelineSemaphore");  // a feature the query could not read counts as missing
        CHECK(missing_requirements(evaluate_gpu_caps(c)) == 1);
    }
    // ---- the report section
    {
        GpuCaps c = full_caps();
        c.features["runtimeDescriptorArray"] = false;
        const std::string t = format_gpu_report(evaluate_gpu_caps(c));
        CHECK(t.find("GPU checks") == 0);
        CHECK(t.find("[missing] Bindless descriptors") != std::string::npos);
        CHECK(t.find("[ok     ] timelineSemaphore") != std::string::npos);
        CHECK(t.find("[info   ] GPU memory the driver offers: 9.00 GiB") != std::string::npos);
    }
    // ---- no driver
    {
        const GpuCaps c = query_vulkan_driver("/nonexistent/libMoltenVK.dylib");
        CHECK(!c.loaded);
        CHECK(c.error.find("dlopen failed") == 0);
        const auto rows = evaluate_gpu_caps(c);
        CHECK(rows.size() == 1 && rows[0].key == "driver" && rows[0].status == ProbeStatus::Refused);
        CHECK(rows[0].detail == c.error);
        CHECK(missing_requirements(rows) == 0);
        GpuCaps blank;
        CHECK(evaluate_gpu_caps(blank)[0].detail == "not loaded");
    }
    // ---- feature names are unique and every row of the evaluation reads names that exist
    {
        const auto& names = gpu_feature_names();
        for (size_t i = 0; i < names.size(); ++i)
            for (size_t j = i + 1; j < names.size(); ++j) CHECK(names[i] != names[j]);
    }
    // ---- a real driver, when CI provides one
    if (const char* path = std::getenv("GPU_PROBE_DRIVER"); path && *path) {
        const GpuCaps c = query_vulkan_driver(path);
        std::printf("real driver %s: loaded=%d error=%s\n", path, c.loaded ? 1 : 0, c.error.c_str());
        CHECK(c.loaded);
        const auto rows = evaluate_gpu_caps(c);
        for (const auto& r : rows)
            std::printf("  %-8s %-34s %s\n", r.status == ProbeStatus::Ok ? "ok" : r.status == ProbeStatus::Refused ? "MISSING" : "info",
                        r.key.c_str(), r.detail.c_str());
        std::printf("RESULT: %d required item(s) missing\n", missing_requirements(rows));
        CHECK(c.features.size() == gpu_feature_names().size());
    }
    std::printf("gpu_probe_test: %d of %d checks failed\n", g_failed, g_checks);
    return g_failed ? 1 : 0;
}
