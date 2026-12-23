// The shader maker as the app runs it: Python in this process, SPIRV-Cross as a function, several workers.
// shader_maker_test PATHS CACHE PACKAGE EXE STORE WORKERS   (PATHS: sys.path, with colons). maker_test.py compares the store it makes.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>

#include "PythonHost.h"
#include "ShaderMaker.h"

namespace {
int failed = 0;
void check(bool good, const std::string& what, const std::string& why = {}) {
    std::printf("%s  %s%s%s\n", good ? "ok  " : "FAIL", what.c_str(), good || why.empty() ? "" : ": ", good ? "" : why.c_str());
    failed += !good;
}
std::vector<std::string> split(const std::string& text, char at) {
    std::vector<std::string> out;
    std::stringstream in(text);
    for (std::string item; std::getline(in, item, at);) out.push_back(item);
    return out;
}
std::string whole(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 7) return 2;
    const std::string package = argv[3], exe = argv[4], store = argv[5];
    std::string error;
    check(via::python_start({split(argv[1], ':'), argv[0], argv[2]}, error) && via::python_start({}, error), "Python starts, once", error);
    if (failed) return 1;

    via::ShaderMaker maker(store, std::atoi(argv[6]));
    const auto early = maker.make("NoSuchShader");
    check(!early.ok() && !early.error.empty(), "a shader nobody listed is an error", early.status);
    check(maker.prepare(package, exe, error), "the list is made", error);
    const auto listed = maker.status();
    check(listed.shaders > 20 && listed.made == 0 && !listed.making, "and says how many there are", std::to_string(listed.shaders));

    // The game asks for some, two threads for the same one.
    const auto names = split(whole(store + "/maker/order.txt"), '\n');
    std::vector<via::MadeShader> made(5);
    {
        std::vector<std::thread> threads;
        for (size_t i = 0; i < made.size(); ++i) threads.emplace_back([&, i] { made[i] = maker.make(names[i / 2]); });
        for (auto& t : threads) t.join();
    }
    for (size_t i = 0; i < made.size(); ++i) {
        const auto& m = made[i];
        check(m.ok() && m.row.rfind(names[i / 2] + "\t", 0) == 0 && m.line.rfind("{\"name\": \"" + names[i / 2] + "\"", 0) == 0,
              "the game gets " + names[i / 2], m.error);
    }
    maker.make_rest(true);
    const auto before = std::chrono::steady_clock::now();
    while (maker.status().making && std::chrono::steady_clock::now() - before < std::chrono::seconds(120)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    maker.limit(1);  // the others end after what they are making
    check(maker.prepare(package, exe, error), "the list again", error);
    const auto end = maker.status();
    check(end.made + end.refused == end.shaders && end.error.empty(), "every shader is made or refused",
          std::to_string(end.made) + " + " + std::to_string(end.refused) + " of " + std::to_string(end.shaders) + " " + end.error);

    {
        via::ShaderMaker other(store + "-stopped", 1);
        std::thread stopper([&] {
            while (other.status().step.empty()) std::this_thread::yield();
            other.stop();
        });
        check(!other.prepare(package, exe, error) && error == "stopped", "a stopped list says so", error);
        stopper.join();
        check(other.prepare(package, exe, error), "and can be made again", error);
        other.make_rest(true);
    }  // ends in the middle of the work
    std::printf("%s\n", failed ? "FAILED" : "all checks pass");
    return failed != 0;
}
