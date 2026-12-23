#include "gta6rt_metal/own_programs.h"

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace gta6rt::metal {

static std::vector<const OwnProgram*>& programs() {
    static std::vector<const OwnProgram*> all;
    return all;
}

OwnProgram::OwnProgram(const char* n, const char* a, const char* t, int l, bool f) : name(n), about(a), text(t), language(l), fast_math(f) {
    programs().push_back(this);
}

std::string OwnProgram::changed_text() const {
    const char* dir = std::getenv("GTA6RT_METAL_PROGRAM_DIR");
    if (!dir || !*dir) return {};
    std::ifstream in(std::string(dir) + "/" + name + ".metal", std::ios::binary);
    return in ? std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) : std::string();
}

}  // namespace gta6rt::metal

extern "C" const char* gta6rt_metal_own_program(int index, const char** name, const char** about, int* language, int* fast_math) {
    const auto& all = gta6rt::metal::programs();
    if (index < 0 || std::size_t(index) >= all.size()) return nullptr;
    const auto& p = *all[std::size_t(index)];
    if (name) *name = p.name;
    if (about) *about = p.about;
    if (language) *language = p.language;
    if (fast_math) *fast_math = p.fast_math;
    return p.text;
}
