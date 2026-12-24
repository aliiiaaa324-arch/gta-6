// Where the engine keeps its files inside the app's container on iOS. Plain string functions, so that a host test can check them
// (host/tests/ios_state_paths_test.cpp); host/src/ios_entry.cpp is the only user.
//
// Two places, on purpose:
//   - state_dir: what the title writes and a player would mind losing (saves, the overlay the title writes into, the registry, the
//     drives). iOS keeps Library/Application Support and includes it in the phone's backup. It may empty Library/Caches when the phone
//     runs low on storage while the app is not running, so nothing the player made may live there. (The first iOS version put all of
//     it under Library/Caches/PortBeta/run, saves included.)
//   - pipeline_cache_dir: what can be rebuilt, the Vulkan layer's cache folder. It holds the boot manifest (the order in which the
//     title first used its pipelines, so that the next start builds those first) and, for a driver that can use it, the pipeline cache
//     file; on MoltenVK the layer neither reads nor writes that file by default (d3d12_vulkan/STATUS.md). Losing the folder costs a
//     slower start, nothing else, and it stays out of the backup.
#pragma once

#include <string>

namespace gta6rt_ios {

inline std::string container_dir(const char* home) { return std::string(home && *home ? home : "/tmp"); }

inline std::string state_dir(const char* home) { return container_dir(home) + "/Library/Application Support/PortBeta/run"; }

inline std::string pipeline_cache_dir(const char* home) { return container_dir(home) + "/Library/Caches/PortBeta/pipeline_cache"; }

// The Metal renderer's compiled pipelines, rebuildable too.
inline std::string metal_archive_dir(const char* home) { return container_dir(home) + "/Library/Caches/PortBeta/metal_archive"; }

// Where the title's memory is a file while it runs. The file has no name, so the folder always looks empty.
inline std::string title_memory_dir(const char* home) { return container_dir(home) + "/Library/Caches/PortBeta/title_memory"; }

}  // namespace gta6rt_ios
