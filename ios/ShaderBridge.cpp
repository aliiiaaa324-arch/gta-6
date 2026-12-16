#include "ShaderBridge.h"
#include "spirv_msl.hpp"
#include <cstdlib>
#include <cstring>
extern "C" char *VIaShaderToMSL(const uint32_t *words, size_t count) {
 if (!words || count < 5 || count > 16777216 || words[0] != 0x07230203) return nullptr;
 try { spirv_cross::CompilerMSL compiler(words,count); auto options=compiler.get_msl_options(); options.platform=spirv_cross::CompilerMSL::Options::iOS; options.set_msl_version(2,3); compiler.set_msl_options(options); auto result=compiler.compile(); auto *out=static_cast<char*>(std::malloc(result.size()+1)); if(out) std::memcpy(out,result.c_str(),result.size()+1); return out; } catch (...) { return nullptr; }
}
extern "C" void VIaShaderFree(char *text) { std::free(text); }
