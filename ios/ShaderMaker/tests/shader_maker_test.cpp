// The shader maker as the app runs it: Python in this process, SPIRV-Cross as a function, several workers. What it makes is read as the
// engine reads it.
// shader_maker_test PATHS CACHE PACKAGE EXE STORE WORKERS BROKEN   (PATHS: sys.path, with colons; BROKEN: a package with a shader that
// cannot be made, BrokenPs, no texture pool that can be read, and in good/ one that can beside one that cannot). maker_test.py compares
// the store it makes.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

#include <gta6rt_shaderc_msl/catalog.h>

#include "PythonHost.h"
#include "ShaderMaker.h"
#include "shader_library.h"

namespace {
namespace fs = std::filesystem;
const via::Stop kGoOn = [] { return false; };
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

// The index's entry of a shader, found as the engine finds it: by the program in the game's own container.
const leonida::ShaderEntry* entry_of(const leonida::ShaderLibrary& library, const std::string& store, const std::string& name) {
    const std::string text = whole(store + "/apple/dxbc/" + name + ".dxbc");
    const std::string hash = leonida::sha256_hex(leonida::fssm_program({reinterpret_cast<const uint8_t*>(text.data()), text.size()}));
    for (const char* stage : {"vs", "ps", "ms", "cs"})
        for (const auto* entry : library.candidates(stage, hash))
            if (entry->name == name) return entry;
    return nullptr;
}

// Every shader that has a row has its text and its whole entry, and its program where it needs that.
void read_store(const std::string& store, int made) {
    leonida::ShaderLibrary library;
    gta6rt::shaderc_msl::Catalog catalog;
    std::string error;
    check(library.load(store + "/apple/spirv", &error), "the engine reads the index", error);
    check(catalog.load(store + "/apple/metal/runs/main/manifest.tsv", &error) && int(catalog.size()) == made, "and the rows", error);
    int entries = 0, texts = 0, programs = 0;
    std::string lost;
    for (const auto& row : catalog.entries()) {
        texts += !whole(catalog.library_path(row)).empty();
        if (row.name.find('/') != std::string::npos) continue;
        const auto* entry = entry_of(library, store, row.name);
        const auto* found = entry && !entry->made ? library.whole(*entry) : nullptr;
        ++entries;
        if (!found || found->name != row.name) lost += " " + row.name;
        else if (found->uses_code_base && library.code(*found).empty()) lost += " the program of " + row.name;
        else programs += found->uses_code_base;
    }
    check(texts == made && entries > 10 && programs > 0 && lost.empty(), "and finds what each row names", std::to_string(texts) + " texts, " + std::to_string(programs) + " programs, lost:" + lost);
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 8) return 2;
    const std::string package = argv[3], exe = argv[4], store = argv[5];
    std::string error;
    check(via::python_start({split(argv[1], ':'), argv[0], argv[2]}, error) && via::python_start({}, error), "Python starts, once", error);
    if (failed) return 1;

    via::ShaderMaker maker(store, std::atoi(argv[6]));
    const auto early = maker.make("NoSuchShader");
    check(!early.ok() && !early.error.empty(), "a shader nobody listed is an error", early.status);
    check(maker.prepare(package, exe, kGoOn, error), "the list is made", error);
    const auto listed = maker.status();
    check(listed.shaders > 20 && listed.made == 0 && !listed.making, "and says how many there are", std::to_string(listed.shaders));

    // The game asks for some, two threads for the same one.
    const auto names = split(whole(store + "/maker/order.txt"), '\n');
    leonida::ShaderLibrary library;
    check(library.load(store + "/apple/spirv", &error), "the engine reads the list", error);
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
        const auto* entry = entry_of(library, store, names[i / 2]);
        gta6rt::shaderc_msl::ShaderEntry row;
        check(entry && !entry->made && (i % 2 || !library.whole(*entry)), "which the engine knew only from the list");
        check(library.add_made(m.line) && entry && library.whole(*entry) && library.whole(*entry)->name == names[i / 2] &&
              gta6rt::shaderc_msl::Catalog::read_row(m.row, row) && row.name == names[i / 2] && row.stage == entry->stage, "and knows now");
    }
    maker.make_rest(true);
    const fs::path profile = fs::path(store) / "apple/bcpack/history.bcph";
    int pools = 0;
    bool asked = false, beside = false, halfway = false;
    const auto until = [](const std::function<bool()>& ready) {
        for (int i = 0; i < 3000 && !ready(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
        return ready();
    };
    const auto look = [&] {  // the profile's worker asks this now and then
        const auto now = maker.status();
        halfway |= now.step == "textures" && now.done > 0 && now.done < now.total;
        if (!std::exchange(asked, true)) beside = until([&] { return maker.status().made > now.made; });
        return false;
    };
    check(maker.textures(package, look, pools, error) && pools == 3, "the texture profile is made", error);
    check(halfway, "and it says how far it is");
    check(beside && until([&] { return !maker.status().making; }), "while the other workers make shaders");
    check(fs::exists(profile) && fs::file_size(profile) == 60936 && !fs::exists(store + "/maker/textures"), "and is where the engine looks");
    const auto written = fs::last_write_time(profile);
    maker.limit(1);  // the others end after what they are making
    check(maker.textures(package, kGoOn, pools, error) && pools == 3 && fs::last_write_time(profile) == written, "a second start keeps it", error);
    check(maker.prepare(package, exe, kGoOn, error), "the list again", error);
    const auto end = maker.status();
    check(end.made + end.refused == end.shaders && end.error.empty(), "every shader is made or refused",
          std::to_string(end.made) + " + " + std::to_string(end.refused) + " of " + std::to_string(end.shaders) + " " + end.error);
    check(maker.refusals().empty(), "and none is refused");
    read_store(store, end.made);

    {
        via::ShaderMaker other(store + "-stopped", 1);
        std::atomic<int> asked = 0;
        check(!other.prepare(package, exe, [&] { return ++asked > 3; }, error) && error == "stopped", "a stopped list says so", error);
        check(other.prepare(package, exe, kGoOn, error), "and can be made again", error);
        asked = 0;
        check(!other.textures(package, [&] { return ++asked > 12; }, pools, error) && error == "stopped", "a stopped profile too", error);
        check(!fs::exists(store + "-stopped/apple/bcpack/history.bcph") && !fs::exists(store + "-stopped/maker/textures"), "and leaves nothing");
        other.make_rest(true);
    }  // ends in the middle of the work
    {
        via::ShaderMaker other(store + "-broken", 1);
        check(other.prepare(argv[7], exe, kGoOn, error), "a game with a broken shader is listed", error);
        check(!other.make("BrokenPs").ok() && other.make("BackgroundPs").ok() && other.status().refused == 1, "only that one is refused");
        const auto told = other.refusals();
        check(told.size() == 1 && told[0].rfind("BrokenPs: ", 0) == 0 && other.refusals().empty(), "and told once", told.empty() ? "" : told[0]);
        check(!other.textures(argv[7], kGoOn, pools, error) && error.find("no texture pool can be read") != std::string::npos, "texture pools that cannot be read are an error", error);
        const std::string good = std::string(argv[7]) + "/good";
        const fs::path made_of_one = fs::path(store + "-broken") / "apple/bcpack/history.bcph";
        check(other.textures(good, kGoOn, pools, error) && pools == 1 && fs::exists(made_of_one), "one that can be read is enough", error);
        check(other.textures(fs::path(exe).parent_path() / "pack/one/data/none", kGoOn, pools, error) && pools == 0 && !fs::exists(made_of_one), "a game without any needs no profile, and an old one goes", error);
    }
    std::printf("%s\n", failed ? "FAILED" : "all checks pass");
    return failed != 0;
}
