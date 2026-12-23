// SPIRV-Cross's command line as a function, because an iOS app cannot start programs.
#pragma once
#include <string>
#include <vector>

namespace via {

// The program's exit code for `arguments` (without its own name), and what it says. Any thread, several at a time.
int spirv_cross(const std::vector<std::string>& arguments, std::string& out, std::string& err);
// Of the sources in ios/third_party/spirv-cross.
const char* spirv_cross_revision();

}  // namespace via
