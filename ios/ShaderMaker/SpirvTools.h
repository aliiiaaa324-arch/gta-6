// What the form with two console lanes a thread needs of SPIRV-Tools (shaders_vk/translator-fork/tools/lanes_in_thread.py), as functions,
// because an iOS app cannot start programs. Any thread, several at a time. False: `error` says why.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace via {

// What `spirv-opt --target-env=vulkan1.2 --skip-validation --preserve-interface --preserve-bindings --scalar-replacement=0 --ssa-rewrite
// --eliminate-dead-code-aggressive` makes of the module, to the byte.
bool spirv_ssa(const std::uint32_t* words, std::size_t count, std::vector<std::uint32_t>& out, std::string& error);

// What `spirv-val --target-env vulkan1.2 --allow-offset-texture-operand` says about it.
bool spirv_valid(const std::uint32_t* words, std::size_t count, std::string& error);

}  // namespace via
