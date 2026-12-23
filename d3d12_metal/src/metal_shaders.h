#pragma once

// Translated shaders as Metal libraries: port/shaderc_msl's store (manifest + content-addressed metallibs, the split
// recipe: one argument buffer per contract binding), and the same recipe run on demand for a shader the store does
// not have yet. Builds run on worker threads of this class (never a title thread), at most two tool processes at
// once, each `metal -c` under the recipe's own timeout. A pipeline whose shader is still building is created by the
// caller once on_ready runs; until then its draws and dispatches are skipped (counted), so no title thread waits for
// a compile and the title's 30 s hang watchdog is not fed by it.

#include "metal_context.h"

#include <gta6rt_shaderc_msl/catalog.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace leonida {

class MetalShaders {
public:
    struct Config {
        std::string manifest;     // port/build/shaderc_msl/runs/main/manifest.tsv
        std::string spirv_root;   // the corpus the store was built from (spike/s2-make-game/work/shaders/spirv)
        std::string spirv_fallback;  // a shader missing there is built from here (the layer's LEONIDA_SHADERS corpus)
        std::string store;        // where on-demand builds go (<store>/cas)
        std::string tool;         // port/shaderc_msl/tools/shaderc_msl.py; empty: no on-demand builds (the iPhone)
        unsigned builders = 2;
        // Manifests (same root as `manifest`) whose rows replace the store's by name, the first listed winning:
        // d3d12_metal/tools/msl_overlay.py and msl_instrument.py write them.
        std::vector<std::string> overlays;
        // The fmix32 rebuild's overlay (one of `overlays`) when the descriptor table hashes with fnv1a_fmix32, else
        // empty. Set: a row served from any other manifest whose tables include the table binding probes with bare
        // FNV-1a and misses every key; such rows are counted and the first ones named (stats().stale_hash_rows).
        std::string fmix32_overlay;
    };
    MetalShaders(gpu::Device& device, Config config);
    ~MetalShaders();
    MetalShaders(const MetalShaders&) = delete;
    MetalShaders& operator=(const MetalShaders&) = delete;

    struct Library {
        std::shared_ptr<gpu::ShaderLibrary> library;
        std::string entry;
    };
    // The library of shader `name` (index.json name, "library/..." for the pipeline library's), `stage` vs/ps/cs/ms.
    // A shader the store lacks is queued for a build and `ready` runs on a builder thread when it ends (with or
    // without a library); null library then, with `pending` set. `error` says why there is none otherwise.
    // `variant` "dual": a pixel shader built with the recipe's --dual-source pass (blend source 1 written at Location
    // 0 Index 1, for dual-source-blend PSOs); an on-demand build, kept apart from the store's library, or, when the
    // store's row is MSL text (msl_text.h), that text with the output moved.
    Library find(const std::string& name, const std::string& stage, std::function<void()> ready, bool* pending,
                 std::string* error, const std::string& variant = {});
    // A library the manifest names by its store-relative path (the split64 route's mesh and object libraries).
    // `label` names the shader in the compile errors of a text row (the iPhone app's code editor finds it by that name).
    Library load_relative(const std::string& relative, std::string* error, const std::string& label = {});
    const gta6rt::shaderc_msl::ShaderEntry* manifest_entry(const std::string& name) const {
        const Reloaded* now = reloaded_.load(std::memory_order_acquire);
        if (now)
            if (const auto* e = now->rows.find(name)) return e;
        for (std::size_t i = 0; i < overlays_.size(); ++i)
            if (!now || overlay_paths_[i] != now->path)
                if (const auto* e = overlays_[i].find(name)) return e;
        return catalog_.find(name);
    }
    // Reads the overlay at `path` again while the title runs, in place of what it said before, and names the shaders that
    // have another row now. Its rows win over the other overlays'; one that is gone from it goes back to them. The caller
    // makes the pipelines of the named shaders again (reload_metal_shaders in shims/d3d12_metal_device.cpp).
    bool reload_overlay(const std::string& path, std::vector<std::string>* changed, std::string* error);
    bool loaded() const { return catalog_loaded_; }
    // The fmix32 check of `name`'s row for a library loaded without find() (the split64 route's mesh library).
    void note_row(const std::string& name);

    struct Stats {
        std::uint64_t store_hits = 0, built = 0, build_failures = 0, queued = 0, libraries = 0;
        double build_seconds = 0, load_seconds = 0;
        bool fmix32_check = false;
        std::uint64_t fmix32_rows = 0, stale_hash_rows = 0;  // distinct rows checked; of them read the table with FNV-1a
    };
    Stats stats() const;
    void stop(unsigned wait_ms);

private:
    struct Job {
        std::string name, stage, variant;
        std::vector<std::function<void()>> waiters;
    };
    Library load_locked(const std::string& path, std::string* error, const std::string& variant = {}, const std::string& label = {});
    Library load_text_locked(const std::string& path, const std::string& variant, std::string* error, const std::string& label);
    void check_hash_locked(const std::string& name, const gta6rt::shaderc_msl::ShaderEntry& e);
    bool load_overlay(const std::string& path, gta6rt::shaderc_msl::Catalog& rows, std::string* error) const;
    void builder();
    bool build(const std::string& name, const std::string& stage, const std::string& variant, std::string& metallib,
               std::string& error);

    gpu::Device& device_;
    Config config_;
    gta6rt::shaderc_msl::Catalog catalog_;
    std::vector<gta6rt::shaderc_msl::Catalog> overlays_;
    std::vector<std::string> overlay_paths_;
    struct Reloaded {
        std::string path;
        gta6rt::shaderc_msl::Catalog rows;
    };
    std::vector<std::unique_ptr<const Reloaded>> reloads_;  // all of them: manifest_entry hands out their rows
    std::atomic<const Reloaded*> reloaded_{nullptr};        // the last one
    int fmix32_index_ = -1;
    std::set<std::string> hash_checked_;
    bool catalog_loaded_ = false;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::map<std::string, Library> by_path_;
    std::map<std::string, std::string> built_;   // name -> metallib path, on-demand builds
    std::map<std::string, std::string> failed_;  // name -> reason
    std::map<std::string, Job> jobs_;
    std::deque<std::string> order_;
    std::vector<std::thread> threads_;
    bool stopping_ = false;
    Stats stats_;
};

}  // namespace leonida
