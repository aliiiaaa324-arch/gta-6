// Scripts that a person changed on the phone, as the developer build runs them (scripts.py): the check, the line where one gave up, another
// try with the next change, and a way out of an endless loop.
// scripts_test PATHS CACHE TRANSLATOR PACKAGE EXE STORE   (PATHS: sys.path, with colons, last the folder of maker.py; TRANSLATOR:
// rdna2spirv.py). maker_test.py compares the store it leaves.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include "PythonHost.h"
#include "ShaderMaker.h"

namespace {
namespace fs = std::filesystem;
const via::Stop kGoOn = [] { return false; };
int failed = 0;
void check(bool good, const std::string& what, const std::string& why = {}) {
    std::printf("%s  %s%s%s\n", good ? "ok  " : "FAIL", what.c_str(), good || why.empty() ? "" : ": ", good ? "" : why.c_str());
    std::fflush(stdout);
    failed += !good;
}
std::string whole(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
size_t lines_in(const std::string& text) { return size_t(std::count(text.begin(), text.end(), '\n')); }

// Writes the changed text of one script. Returns the file that names it.
std::string changed(const std::string& folder, const std::string& version, const std::string& name, const std::string& text) {
    fs::create_directories(folder + "/" + version);
    std::ofstream(folder + "/" + version + "/" + name) << text;
    std::ofstream(folder + "/" + version + ".table") << name << "\t" << version << "/" << name << "\n";
    return folder + "/" + version + ".table";
}

via::MakerStatus made_all(via::ShaderMaker& maker) {
    maker.make_rest(true);
    via::MakerStatus now = maker.status();
    for (int i = 0; now.making && i < 6000; ++i, now = maker.status()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
    return now;
}

// Runs `work`, which cannot end with the scripts as they are, and takes the app's own again.
void freed(via::ShaderMaker& maker, const std::string& what, const std::function<bool(std::string&)>& work) {
    std::atomic<bool> ended = false, good = false;
    std::string error;
    std::thread caught([&] { good = work(error), ended = true; });
    std::this_thread::sleep_for(std::chrono::seconds(1));
    check(!ended, what + " that never ends");
    const auto began = std::chrono::steady_clock::now();
    maker.scripts("");
    check(std::chrono::steady_clock::now() - began < std::chrono::seconds(10), "is left when the script is changed again");
    caught.join();
    check(good, "and done with that", error);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 7) return 2;
    const std::string paths = argv[1], package = argv[4], exe = argv[5], store = argv[6], folder = store + "-scripts";
    const std::string own = whole(argv[3]), own_maker = whole(paths.substr(paths.rfind(':') + 1) + "/maker.py");
    via::PythonSetup setup{{}, argv[0], argv[2]};
    std::stringstream in(paths);
    for (std::string path; std::getline(in, path, ':');) setup.paths.push_back(path);
    std::string error;
    std::vector<via::ScriptNote> notes;
    check(!own.empty() && !own_maker.empty() && via::python_start(setup, error), "Python starts", error);
    if (failed) return 1;

    check(via::python_check(own, "rdna2spirv.py", notes, error) && notes.empty(), "nothing is wrong with the app's own script", error + (notes.empty() ? "" : notes[0].text));
    check(via::python_check("def f(:\n    pass\n", "a.py", notes, error) && notes.size() == 1 && notes[0].error && notes[0].line == 1 && notes[0].column == 7,
          "a script that cannot run is an error at its place", error);
    check(via::python_check("import os\nprint(os.name, helo)\n", "a.py", notes, error) && notes.size() == 1 && !notes[0].error && notes[0].line == 2 &&
              notes[0].column == 16 && has(notes[0].text, "helo"), "a name that nothing defines is a warning", error);

    const std::string wrapped = own + "\n\n_own_translate = translate\n\n\ndef translate(path):\n";
    const std::string refuses = wrapped + "    if \"ManyPs\" in path:\n        raise Unsupported(\"not today\")\n    return _own_translate(path)\n";
    const std::string told = "ManyPs: not today (rdna2spirv.py, line " + std::to_string(lines_in(refuses) - 1) + ")";
    {
        via::ShaderMaker maker(store, 2);
        maker.scripts(changed(folder, "refuses", "rdna2spirv.py", refuses));
        check(maker.prepare(package, exe, kGoOn, error), "the list is made", error);
        const auto now = made_all(maker);
        const auto refusals = maker.refusals();
        check(now.refused == 1 && now.made == now.shaders - 1, "a changed script is used", std::to_string(now.made) + " of " + std::to_string(now.shaders) + " " + now.error);
        check(refusals == std::vector{told}, "and says in which line it gave up", refusals.empty() ? "" : refusals[0]);
    }
    via::ShaderMaker maker(store, 2);
    check(maker.prepare(package, exe, kGoOn, error) && maker.refusals() == std::vector{told}, "the next start of the app says it again", error);

    maker.scripts(changed(folder, "loops", "rdna2spirv.py", wrapped + "    while True:\n        pass\n"));
    freed(maker, "a shader", [&](std::string& why) {
        const auto made = maker.make("BackgroundPs");
        why = made.error;
        return made.ok();
    });
    maker.scripts(changed(folder, "lists", "maker.py", own_maker + "\n\ndef prepare(*_):\n    while True:\n        try:\n            pass\n        except BaseException:\n            pass\n"));
    freed(maker, "a list", [&](std::string& why) { return maker.prepare(package, exe, kGoOn, why); });

    maker.scripts(changed(folder, "lost", "rdna2spirv.py", "import no_such_module\n" + own));
    const auto stopped = maker.make("FewPs");
    check(stopped.status == "stopped" && stopped.error.rfind("ModuleNotFoundError: No module named 'no_such_module' (rdna2spirv.py, line 1)\nTraceback", 0) == 0 &&
              maker.status().error == stopped.error, "a script that cannot start says why, and the way there", stopped.error);
    maker.scripts(changed(folder, "open", "maker.py", "x = (\n"));
    check(!maker.prepare(package, exe, kGoOn, error) && error.rfind("SyntaxError: '(' was never closed (maker.py, line 1)\n", 0) == 0, "also one that cannot be read", error);
    maker.scripts("");
    check(maker.make("FewPs").ok(), "and does no harm once it is changed");

    check(maker.prepare(package, exe, kGoOn, error, true), "after a change the refused shaders are tried again", error);
    auto now = maker.status();
    check(now.refused == 0 && now.made == now.shaders - 2 && now.trying == 2 && maker.refusals().empty(), "and the mesh shader that was made without knowing one",
          std::to_string(now.made) + " of " + std::to_string(now.shaders));
    now = made_all(maker);
    check(now.made == now.shaders && now.refused == 0 && now.error.empty() && maker.refusals().empty(), "now all are made", now.error);
    check(now.trying == 0 && now.tried_made == 2 && now.tried_refused == 0, "and it is known how the second try ended");
    std::printf("%s\n", failed ? "FAILED" : "all checks pass");
    return failed != 0;
}
