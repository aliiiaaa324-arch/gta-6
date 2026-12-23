// The app's embedded Python. Nothing here belongs to iOS: the Linux tests run the same code.
#pragma once
#include <string>
#include <vector>

namespace via {

struct PythonSetup {
    std::vector<std::string> paths;  // sys.path: the standard library, its compiled modules, our scripts
    std::string executable;          // the app's program: iOS wants the compiled modules in Frameworks beside it (*.fwork name them)
    std::string cache;               // folder for the compiled form of scripts
};

// Starts Python, once in the life of the process. On false `error` says why; every later call gives the same answer.
bool python_start(const PythonSetup& setup, std::string& error);

}  // namespace via
