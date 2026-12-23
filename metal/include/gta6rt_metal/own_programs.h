#pragma once

// The GPU programs the engine holds as Metal text and compiles itself when it starts. GTA6RT_METAL_PROGRAM_DIR names a folder whose
// NAME.metal is compiled in place of the program NAME; a text Metal refuses is reported and the engine's own is used. The code editor of
// the iPhone app shows the texts and writes that folder (ios/App/CodeEdits.h).

#include <cstdio>
#include <string>

extern "C" {
// The text of program `index`, counted from 0 in no particular order; null past the last one. `about` says in a few words what it does.
// `language` is Metal's version times ten (0: the system's newest), `fast_math` whether it is compiled with that.
const char* gta6rt_metal_own_program(int index, const char** name, const char** about, int* language, int* fast_math);
}

namespace gta6rt::metal {

struct OwnProgram {
    const char *name, *about, *text;
    int language;
    bool fast_math;

    OwnProgram(const char* name, const char* about, const char* text, int language, bool fast_math);  // must live as long as the process
    std::string changed_text() const;  // "" without one

    // `compile(text, error)` makes the library of a text, or returns null and says why.
    template <class Compile> auto library(Compile&& compile, std::string* error) const {
        if (const std::string changed = changed_text(); !changed.empty()) {
            std::string why;
            if (auto lib = compile(changed.c_str(), &why)) {
                std::fprintf(stderr, "[metal] program %s: the changed text is used\n", name);
                return lib;
            }
            std::fprintf(stderr, "[metal] program %s: the changed text does not compile, the engine's own is used: %s\n", name, why.c_str());
        }
        return compile(text, error);
    }
};

}  // namespace gta6rt::metal
