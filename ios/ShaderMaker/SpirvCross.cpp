// main.cpp of SPIRV-Cross is compiled in here with its output and its exits redirected. Shaders on the phone go through the same code
// with the same arguments as on a computer (shaderc_msl/tools/shaderc_msl.py), so the Metal texts are the same.
#include "SpirvCross.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "spirv_cpp.hpp"
#include "spirv_cross_util.hpp"
#include "spirv_glsl.hpp"
#include "spirv_hlsl.hpp"
#include "spirv_msl.hpp"
#include "spirv_parser.hpp"
#include "spirv_reflect.hpp"

namespace {
struct Exit { int code; };
struct Said { std::string *out, *err; };
thread_local Said said;

[[noreturn]] void leave(int code) { throw Exit{code}; }

[[gnu::format(printf, 2, 3)]] int say(FILE* file, const char* format, ...) {
    std::string* text = file == stderr ? said.err : file == stdout ? said.out : nullptr;
    va_list arguments, again;
    va_start(arguments, format);
    va_copy(again, arguments);
    int length;
    if (text) {
        length = std::vsnprintf(nullptr, 0, format, arguments);
        if (length > 0) {
            const size_t at = text->size();
            text->resize(at + size_t(length) + 1);
            std::vsnprintf(text->data() + at, size_t(length) + 1, format, again);
            text->pop_back();
        }
    } else {
        length = std::vfprintf(file, format, arguments);
    }
    va_end(again);
    va_end(arguments);
    return length;
}
}  // namespace

#define HAVE_SPIRV_CROSS_GIT_VERSION
#define main spirv_cross_main
#define exit leave
#define fprintf say
#define printf(...) say(stdout, __VA_ARGS__)
#include "../third_party/spirv-cross/main.cpp"
#undef main
#undef exit
#undef fprintf
#undef printf

namespace via {

int spirv_cross(const std::vector<std::string>& arguments, std::string& out, std::string& err) {
    std::string name = "spirv-cross";
    std::vector<std::string> copies = arguments;
    std::vector<char*> argv = {name.data()};
    for (std::string& argument : copies) argv.push_back(argument.data());
    const int argc = int(argv.size());
    argv.push_back(nullptr);
    said = {&out, &err};
    try {
        return spirv_cross_main(argc, argv.data());
    } catch (const Exit& e) {
        return e.code;
    }
}

const char* spirv_cross_revision() { return SPIRV_CROSS_GIT_REVISION; }

}  // namespace via
