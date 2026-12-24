// Host test of CodeEdits.cpp: the settings text, the names read out of a program file, changed shaders and programs kept in the app's
// own folder, what a run is given (read back with the engine's own manifest reader), Metal's messages, and the console's commands.
// Everything in the shader folder it reads is made here.
#include "../CodeEdits.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unistd.h>
#include <vector>

#include "../../../d3d12_metal/src/msl_text.h"
#include "../../../shaderc_msl/include/gta6rt_shaderc_msl/catalog.h"

using namespace via::app;
namespace fs = std::filesystem;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static fs::path g_dir;

static std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
static void put(const fs::path& p, const std::string& s) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << s;
}
static std::string value_of(const CodeFolder::Run& run, const std::string& name) {
    for (const auto& [n, v] : run.env)
        if (n == name) return v;
    return {};
}
static bool has(const std::vector<std::string>& lines, const std::string& what) {
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
}

// A packed text (.mslz) with a zlib stream of stored blocks.
static std::string packed(const std::string& text) {
    std::string z = "\x78\x01";
    for (size_t at = 0; at < text.size() || at == 0;) {
        const size_t n = std::min<size_t>(text.size() - at, 65535);
        z += static_cast<char>(at + n == text.size());
        for (const size_t v : {n, ~n}) z += static_cast<char>(v & 255), z += static_cast<char>(v >> 8 & 255);
        z += text.substr(at, n);
        at += n;
    }
    uint32_t a = 1, b = 0;
    for (unsigned char c : text) a = (a + c) % 65521, b = (b + a) % 65521;
    const uint32_t sum = b << 16 | a, size = static_cast<uint32_t>(text.size());
    for (int i = 3; i >= 0; --i) z += static_cast<char>(sum >> (8 * i) & 255);
    std::string head = "MSLZ";
    for (int i = 0; i < 4; ++i) head += static_cast<char>(size >> (8 * i) & 255);
    return head + z;
}

static void settings_text() {
    CHECK(is_setting_name("GTA6RT_GPU") && is_setting_name("LEONIDA_PRESENT_UNCAP") && is_setting_name("PORTBETA_HUD") && is_setting_name("MVK_CONFIG_DEBUG"));
    for (const char* no : {"HOME", "DYLD_INSERT_LIBRARIES", "GTA6RT_", "gta6rt_gpu", "GTA6RT_GPU ", "XGTA6RT_GPU", ""}) CHECK(!is_setting_name(no));

    const std::vector<std::string> known = {"GTA6RT_GPU", "GTA6RT_METAL_CB_ABORT_MS", "LEONIDA_PRESENT_UNCAP"};
    const std::string text = "# my settings\n"
                             "GTA6RT_GPU = metal   # the renderer\n"
                             "\n"
                             "  GTA6RT_METAL_CB_ABORT_MS=9000\r\n"
                             "GTA6RT_GPU = \"vulkan\"\n"
                             "GTA6RT_METAL_CB_ABRT_MS = 1\n"
                             "LEONIDA_PRESENT_UNCAP\n"
                             "HOME = /tmp\n"
                             "LEONIDA_PRESENT_UNCAP =\n"
                             "PORTBETA_X = a=b#c";
    const SettingsText s = parse_settings(text, known);
    std::map<std::string, std::string> got;
    for (const Setting& x : s.settings) got[x.name] = x.value;
    CHECK(got.size() == s.settings.size() && got.size() == 4);
    CHECK(got["GTA6RT_GPU"] == "vulkan" && got["GTA6RT_METAL_CB_ABORT_MS"] == "9000" && got["GTA6RT_METAL_CB_ABRT_MS"] == "1" && got["PORTBETA_X"] == "a=b#c");
    const auto note = [&](size_t line) {
        for (const CodeNote& n : s.notes)
            if (n.line == line) return std::string(n.error ? "E " : "W ") + n.text;
        return std::string();
    };
    CHECK(note(5) == "W GTA6RT_GPU is also set in line 2: this value counts");
    CHECK(note(6) == "W the engine in this app does not read GTA6RT_METAL_CB_ABRT_MS: did you mean GTA6RT_METAL_CB_ABORT_MS?");
    CHECK(note(7).starts_with("E ") && note(8).starts_with("E \"HOME\"") && note(9).starts_with("E LEONIDA_PRESENT_UNCAP has no value"));
    CHECK(note(10) == "W the engine in this app does not read PORTBETA_X");
    CHECK(note(2).empty() && note(4).empty() && s.notes.size() == 6);
    CHECK(parse_settings("", known).settings.empty() && parse_settings(text, {}).notes.size() == 4);  // no names known: none doubted

    CHECK(with_setting("", "GTA6RT_GPU", "metal") == "GTA6RT_GPU = metal\n");
    CHECK(with_setting("# x", "GTA6RT_GPU", "metal") == "# x\nGTA6RT_GPU = metal\n");
    CHECK(with_setting("GTA6RT_GPU=1\nLEONIDA_A = 2\n", "GTA6RT_GPU", "metal") == "GTA6RT_GPU = metal\nLEONIDA_A = 2\n");
    CHECK(with_setting("GTA6RT_GPU=1\nGTA6RT_GPU=2", "GTA6RT_GPU", "3") == "GTA6RT_GPU=1\nGTA6RT_GPU = 3");  // the line that counts
    CHECK(parse_settings(with_setting(text, "GTA6RT_GPU", "metal"), known).settings.size() == 4);
    CHECK(without_setting("A\nGTA6RT_GPU=1\n# GTA6RT_GPU=5\nGTA6RT_GPU = 2", "GTA6RT_GPU") == "A\n# GTA6RT_GPU=5\n");
    CHECK(without_setting(text, "GTA6RT_NONE") == text && without_setting("", "GTA6RT_GPU").empty());
}

static void names_in_a_program(const char* self) {
    using namespace std::string_literals;
    const std::string file = "\0GTA6RT_B\0LEONIDA_A\0GTA6RT_B\0[rt] GTA6RT_C is set\0GTA6RT_D=%s\0GTA6RT_\0XGTA6RT_E\0GTA6RT_F"s;
    CHECK((setting_names(file) == std::vector<std::string>{"GTA6RT_B", "LEONIDA_A"}));
    CHECK(setting_names("").empty());
    // This program reads one, so its own file holds the name.
    const char* v = std::getenv("GTA6RT_ONLY_FOR_CODE_EDITS_TEST");
    CHECK(!v || *v);
    if (self) {
        const std::vector<std::string> own = setting_names(slurp(self));
        CHECK(std::binary_search(own.begin(), own.end(), "GTA6RT_ONLY_FOR_CODE_EDITS_TEST"));
    }
}

static const char* const kText = "#include <metal_stdlib>\nkernel void main0() {}\n";

// The shader folder of tools/batch.py --text, by hand: a plain and a packed text, a split mesh shader, and a row with a metallib.
static fs::path shader_folder() {
    const fs::path build = g_dir / "game" / "apple" / "metal";
    const auto tail = [](const std::string& columns_10_to_28) { return "\t-\t-\t0\t-\t-\t" + columns_10_to_28; };
    std::string none = "hw", split = "split64\tcas/dd/mesh.mslz\tcas/dd/object.msl\t3\t96\t110\t0\t0:1";
    for (int i = 0; i < 18; ++i) none += "\t-";
    for (int i = 0; i < 11; ++i) split += "\t-";
    put(build / "runs" / "main" / "manifest.tsv",
        "# shaderc_msl manifest v3 hash=fnv1a_fmix32 root=../..\n"
        "# name key stage entry\n"
        "cs_light\taaaa1111\tcs\tkernel\tcas/aa/light.msl" + tail(none) + "\n"
        "ps_water\tbbbb2222\tps\tfragment\tcas/bb/water.mslz" + tail(none) + "\n"
        "ms_tree\tcccc3333\tms\tmesh\tcas/cc/tree.mslz" + tail(split) + "\n"
        "vs_old\teeee4444\tvs\tvertex\tcas/ee/old.metallib" + tail(none) + "\n");
    put(build / "cas/aa/light.msl", kText);
    put(build / "cas/bb/water.mslz", packed(std::string(200000, 'w')));
    put(build / "cas/cc/tree.mslz", packed("tree"));
    put(build / "cas/dd/mesh.mslz", packed("mesh text"));
    put(build / "cas/dd/object.msl", "object text");
    return build / "runs" / "main" / "manifest.tsv";
}

static std::map<std::string, std::string> contents(const fs::path& dir) {
    std::map<std::string, std::string> out;
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (e.is_regular_file()) out[e.path().string()] = slurp(e.path());
    return out;
}

static void shader_store(const fs::path& manifest) {
    ShaderStore store;
    std::string error, text;
    CHECK(store.open(manifest.string(), &error));
    CHECK(store.texts().size() == 4);  // the metallib is no text; the split mesh shader has two
    const ShaderText* light = store.find("cs_light");
    CHECK(light && light->stage == "cs" && store.key(*light) == "aaaa1111" && store.read(*light, &text, &error) && text == kText);
    const ShaderText* water = store.find("ps_water");
    CHECK(water && store.read(*water, &text, &error) && text == std::string(200000, 'w'));
    const ShaderText *mesh = store.find("ms_tree/mesh"), *object = store.find("ms_tree/object");
    CHECK(mesh && object && store.read(*mesh, &text, &error) && text == "mesh text" && store.read(*object, &text, &error) && text == "object text");
    CHECK(!store.find("ms_tree") && store.has_shader("ms_tree") && !store.find("vs_old") && !store.has_shader("nothing"));

    put(g_dir / "bad" / "manifest.tsv", "cs_light\taaaa\n");
    CHECK(!store.open((g_dir / "bad" / "manifest.tsv").string(), &error) && error.find("line 1: 2 columns") != std::string::npos && store.texts().empty());
    CHECK(!store.open((g_dir / "none.tsv").string(), &error) && !error.empty());
}

static void changes(const fs::path& manifest) {
    const std::map<std::string, std::string> game = contents(g_dir / "game");
    const std::string own = (g_dir / "app" / "code").string();
    const char* program = "kernel void fill() {}\n";
    const auto program_text = [&](const std::string& name) { return name == "builtin" ? program : nullptr; };
    std::string error, text;
    ShaderStore store;
    CHECK(store.open(manifest.string(), &error));

    CodeFolder empty(own);
    CHECK(empty.edits().empty() && empty.settings().empty() && !fs::exists(own));
    CHECK(empty.prepare_run({&store, program_text}, &error).env.empty() && !fs::exists(own));

    CodeFolder folder(own);
    CHECK(folder.save_settings("GTA6RT_GPU = metal\nHOME = /tmp\n", &error));
    CHECK(folder.save({CodeKind::Shader, "cs_light", "aaaa1111", true}, "light 1", &error));
    CHECK(folder.save({CodeKind::Shader, "ms_tree/mesh", "cccc3333", true}, "mesh 1", &error));
    CHECK(folder.save({CodeKind::Shader, "ms_tree/object", "cccc3333", true}, "object 1", &error));
    CHECK(folder.save({CodeKind::Shader, "ps_water", "bbbb2222", false}, "does not compile", &error));
    CHECK(folder.save({CodeKind::Program, "builtin", original_id(program), true}, "kernel void fill() { }\n", &error));
    CHECK(!folder.save({CodeKind::Shader, "a\tb", "k", true}, "x", &error));

    // Started again, everything is there.
    CodeFolder again(own);
    CHECK(again.edits().size() == 5 && again.settings() == folder.settings());
    const CodeEdit* water = again.find(CodeKind::Shader, "ps_water");
    CHECK(water && !water->compiles && again.read(*water, &text, &error) && text == "does not compile");
    CHECK(!again.find(CodeKind::Program, "ps_water") && !again.find(CodeKind::Shader, "builtin"));

    const CodeFolder::Run run = again.prepare_run({&store, program_text}, &error);
    CHECK(run.programs == 1 && run.shaders == 3 && run.left_out.size() == 1 && has(run.left_out, "ps_water: the Metal compiler"));
    CHECK(value_of(run, "GTA6RT_GPU") == "metal" && value_of(run, "HOME").empty());
    CHECK(slurp(value_of(run, "GTA6RT_METAL_PROGRAM_DIR") + "/builtin.metal") == "kernel void fill() { }\n");

    // The overlay as the engine reads it.
    using gta6rt::shaderc_msl::Catalog;
    Catalog engine, overlay;
    CHECK(engine.load(manifest.string(), &error) && overlay.load(value_of(run, "GTA6RT_METAL_SHADER_OVERLAY"), &error));
    CHECK(overlay.size() == 2 && fs::equivalent(overlay.root(), engine.root()));
    const auto engine_reads = [&](const Catalog& c, const std::string& file) {
        std::string t, why;
        return leonida::msl_text::is_text(file) && leonida::msl_text::read(c.path(file), t, &why) ? t : "unreadable: " + why;
    };
    const auto *light = overlay.find("cs_light"), *tree = overlay.find("ms_tree");
    CHECK(light && engine_reads(overlay, light->metallib) == "light 1" && engine_reads(engine, light->metallib) == "light 1");
    CHECK(light && overlay.library_path(*light) == light->metallib && light->key.size() == 16 && light->key != "aaaa1111");
    CHECK(tree && tree->mesh_route == "split64" && tree->split.vmax == 96 && engine_reads(engine, tree->split.mesh_metallib) == "mesh 1" &&
          engine_reads(engine, tree->split.object_metallib) == "object 1" && engine_reads(engine, tree->metallib) == "tree");
    CHECK(engine.find("cs_light") && engine.library_path(*engine.find("cs_light")) == engine.root() + "/cas/aa/light.msl");

    // Another change of the same text: a new key and a new file, so that no pipeline kept from the last run is taken for it. The same
    // change again gives the same ones.
    const std::string key = light ? light->key : "", file = light ? light->metallib : "", mesh_file = tree ? tree->split.mesh_metallib : "";
    CHECK(again.save({CodeKind::Shader, "cs_light", "aaaa1111", true}, "light 2", &error) && again.edits().size() == 5);
    CHECK(again.save({CodeKind::Shader, "ms_tree/mesh", "cccc3333", true}, "mesh 2", &error));
    Catalog second;
    CHECK(second.load(value_of(again.prepare_run({&store, program_text}, &error), "GTA6RT_METAL_SHADER_OVERLAY"), &error));
    const auto* light2 = second.find("cs_light");
    CHECK(light2 && light2->key != key && light2->metallib != file && engine_reads(engine, light2->metallib) == "light 2");
    CHECK(second.find("ms_tree") && second.find("ms_tree")->split.mesh_metallib != mesh_file);
    CHECK(again.save({CodeKind::Shader, "cs_light", "aaaa1111", true}, "light 1", &error));
    Catalog third;
    CHECK(third.load(value_of(again.prepare_run({&store, program_text}, &error), "GTA6RT_METAL_SHADER_OVERLAY"), &error));
    CHECK(third.find("cs_light") && third.find("cs_light")->key == key && third.find("cs_light")->metallib == file);

    // While the engine runs: the same file with the changes as they are now, down to none, and the texts of before are still there.
    const std::string running = value_of(again.prepare_run({&store, program_text}, &error), "GTA6RT_METAL_SHADER_OVERLAY");
    CHECK(again.save({CodeKind::Shader, "cs_light", "aaaa1111", true}, "light 3", &error) && again.update_overlay(store, &error) == running);
    Catalog live;
    CHECK(live.load(running, &error) && live.size() == 2 && live.find("cs_light") && engine_reads(engine, live.find("cs_light")->metallib) == "light 3");
    CHECK(engine_reads(engine, file) == "light 1");
    CHECK(again.save({CodeKind::Shader, "cs_light", "aaaa1111", false}, "a mistake", &error) && again.update_overlay(store, &error) == running);
    CHECK(live.load(running, &error) && live.size() == 1 && !live.find("cs_light"));
    CodeFolder nothing((g_dir / "app" / "other").string());
    CHECK(live.load(nothing.update_overlay(store, &error), &error) && live.size() == 0 && fs::equivalent(live.root(), engine.root()));
    CHECK(again.save({CodeKind::Shader, "cs_light", "aaaa1111", true}, "light 1", &error));

    // The originals are others now, or gone: the changes stay in the folder and out of the run.
    program = "kernel void fill() { /* a new app */ }\n";
    std::string text_of_manifest = slurp(manifest);
    text_of_manifest.replace(text_of_manifest.find("aaaa1111"), 8, "ffff9999");
    put(manifest.parent_path() / "new.tsv", text_of_manifest);
    ShaderStore made_again;
    CHECK(made_again.open((manifest.parent_path() / "new.tsv").string(), &error));
    const CodeFolder::Run other = again.prepare_run({&made_again, program_text}, &error);
    CHECK(other.programs == 0 && other.shaders == 2 && has(other.left_out, "builtin: it was made from another") && has(other.left_out, "cs_light: it was made from another"));
    CHECK(value_of(other, "GTA6RT_METAL_PROGRAM_DIR").empty() && !fs::exists(fs::path(own) / "run" / "programs"));
    const CodeFolder::Run bare = again.prepare_run({}, &error);
    CHECK(bare.env.size() == 1 && bare.left_out.size() == 5 && has(bare.left_out, "there is no shader folder") && has(bare.left_out, "no such program"));
    fs::remove(manifest.parent_path() / "new.tsv");

    // Back to the original.
    CHECK(again.remove(CodeKind::Shader, "cs_light", &error) && again.remove(CodeKind::Shader, "cs_light", &error));
    CHECK(again.edits().size() == 4 && CodeFolder(own).edits().size() == 4);
    size_t texts = 0;
    for (const auto& e : fs::directory_iterator(fs::path(own) / "shaders")) texts += e.path().extension() == ".metal";
    CHECK(texts == 3);

    CHECK(contents(g_dir / "game") == game);  // the game folder was only read

    // A folder that cannot be written says so.
    put(g_dir / "file", "x");
    CodeFolder blocked((g_dir / "file" / "code").string());
    error.clear();
    CHECK(!blocked.save_settings("GTA6RT_GPU = metal\n", &error) && !error.empty());
}

static void scripts() {
    const std::string own = (g_dir / "app" / "scripts").string(), use = own + "/scripts-in-use";
    std::map<std::string, std::string> app = {{"maker.py", "print('app')\n"}, {"spv.py", "x = 1\n"}};
    const Originals now = {nullptr, nullptr, [&](const std::string& name) { return app.count(name) ? original_id(app[name]) : std::string(); }};
    std::string error;
    CodeFolder folder(own);
    CHECK(folder.script_table(now, &error).empty() && !fs::exists(own));
    CHECK(folder.save({CodeKind::Script, "maker.py", original_id(app["maker.py"]), true}, "print('mine')\n", &error));
    CHECK(folder.save({CodeKind::Script, "spv.py", original_id(app["spv.py"]), false}, "x = (\n", &error));
    const std::string table = folder.script_table(now, &error), first = "maker.py\t" + original_id("print('mine')\n") + "/maker.py\n";
    CHECK(slurp(table) == first && slurp(fs::path(use) / original_id("print('mine')\n") / "maker.py") == "print('mine')\n");
    CHECK(folder.left_out(*folder.find(CodeKind::Script, "spv.py"), now) == "it cannot run as it is");

    // The same text keeps its file, another one gets another, and the old one goes.
    const auto written = fs::last_write_time(fs::path(use) / original_id("print('mine')\n") / "maker.py");
    CHECK(CodeFolder(own).script_table(now, &error) == table && fs::last_write_time(fs::path(use) / original_id("print('mine')\n") / "maker.py") == written);
    CHECK(folder.save({CodeKind::Script, "maker.py", original_id(app["maker.py"]), true}, "print('two')\n", &error));
    CHECK(folder.save({CodeKind::Script, "spv.py", original_id(app["spv.py"]), true}, "x = 2\n", &error));
    CHECK(folder.script_table(now, &error) == table);
    std::map<std::string, std::string> files = contents(use);
    CHECK(files.size() == 3 && files[use + "/" + original_id("print('two')\n") + "/maker.py"] == "print('two')\n" && files[use + "/" + original_id("x = 2\n") + "/spv.py"] == "x = 2\n");

    // A new app with another maker.py and without spv.py.
    app = {{"maker.py", "print('new app')\n"}};
    CHECK(folder.script_table(now, &error).empty() && contents(use).empty());
    const CodeFolder::Run run = folder.prepare_run(now, &error);
    CHECK(run.left_out.size() == 2 && has(run.left_out, "maker.py: it was made from another") && has(run.left_out, "spv.py: this app has no such script"));
    CHECK(folder.remove(CodeKind::Script, "maker.py", &error) && CodeFolder(own).edits().size() == 1);
}

static void compiler_messages() {
    const std::string message = "Compilation failed: \n\nprogram_source:12:5: error: use of undeclared identifier 'colour'\n    colour = 1;\n    ^\n"
                                "program_source:20:11: warning: unused variable 'x' [-Wunused-variable]\n"
                                "program_source:21:3: note: candidate function not viable\nprogram_source:7:1: fatal error: 'foo.h' file not found\n";
    const std::vector<CodeNote> n = compiler_notes(message);
    CHECK(n.size() == 3);
    if (n.size() == 3) {
        CHECK(n[0].line == 12 && n[0].column == 5 && n[0].error && n[0].text == "use of undeclared identifier 'colour'");
        CHECK(n[1].line == 20 && !n[1].error && n[1].text == "unused variable 'x' [-Wunused-variable]");
        CHECK(n[2].line == 7 && n[2].error && n[2].text == "'foo.h' file not found");
    }
    for (const char* none : {"", "Compiler encountered an internal error", "program_source:", "program_source:1", "program_source:1:2", "program_source:x:1: error: a",
                             "program_source:99999999999999999999999:1: error: a"})
        CHECK(compiler_notes(none).empty());
}

static void console_lines() {
    const KnownCode known = {[](std::string_view w) { return w == "GTA6RT_METAL_FOOTPRINT_CAP_MB"; }, [](std::string_view w) { return w == "builtin" || w == "upscaler"; },
                             [](std::string_view w) { return w == "cs_light" || w == "ps_water" || w == "vs_old" || w == ",odd" || w == "ms_tree/mesh"; },
                             [](std::string_view w) { return w == "maker.py" || w == "rdna2spirv.py"; }};
    struct {
        const char* line;
        CodeRef::Kind kind;
        const char* name;
        size_t at;
    } const cases[] = {
        // The engine's own lines: metal/src/mtl_pipeline.mm, d3d12_metal/cache/src/pcache.cpp, d3d12_metal_device.cpp, own_programs.h.
        {"[rt] pcache: pipeline failed at first use (vs_old,ps_water): library ps_water: Compilation failed:  program_source:12:5: error: use of undeclared identifier 'colour' colour = 1; ^",
         CodeRef::Kind::Shader, "ps_water", 12},
        {"[rt] pcache: prebuild failed (cs_light): Threadgroup memory size (36864) exceeds the maximum threadgroup memory allowed (32768)", CodeRef::Kind::Shader, "cs_light", 0},
        {"[rt] d3d12-metal: render pipeline creation failed: vs_none,ps_water", CodeRef::Kind::Shader, "ps_water", 0},
        {"[rt] d3d12-metal: no Metal library for ms_tree/mesh: MSL text damaged: /x/y.mslz", CodeRef::Kind::Shader, "ms_tree/mesh", 0},
        {"[rt] pcache: prebuild failed (,odd,vs_none): x", CodeRef::Kind::Shader, ",odd", 0},
        {"[metal] program builtin: the changed text does not compile, the engine's own is used: program_source:3:1: error: unknown type name 'kernl'", CodeRef::Kind::Program, "builtin", 3},
        {"[rt] d3d12-metal: footprint over GTA6RT_METAL_FOOTPRINT_CAP_MB=9000: stopping", CodeRef::Kind::Setting, "GTA6RT_METAL_FOOTPRINT_CAP_MB", 0},
        {"the program upscaler.", CodeRef::Kind::Program, "upscaler", 0},
        // d3d12_metal/src/metal_left_out.h
        {"[rt] error: not drawn: vs_old,ps_water (draw indexed): Metal refused the pipeline: library ps_water: Compilation failed:  program_source:12:5: error: use of undeclared identifier 'colour'",
         CodeRef::Kind::Shader, "ps_water", 12},
        {"[rt] warning: not drawn yet: vs_none,ps_water (mesh): pipeline compiling", CodeRef::Kind::Shader, "ps_water", 0},
        {"[rt] error: still not run: cs_light (dispatch): PSO refused: no Metal library: not in the shader store (3 times)", CodeRef::Kind::Shader, "cs_light", 0},
        // ios/ShaderMaker: maker.py (refuse), and Python's own words with the changed text of a script (scripts.py).
        {"A shader cannot be translated: ps_new: v_interp_mov_f32 (rdna2spirv.py, line 4120)", CodeRef::Kind::Script, "rdna2spirv.py", 4120},
        {"[rt] d3d12-metal: on-demand build of cs_light failed: KeyError: 3 (maker.py, line 7)", CodeRef::Kind::Script, "maker.py", 7},
        {"The game's shaders are not listed: Traceback (most recent call last):\n  File \"/a/tools/maker.py\", line 30, in prepare\n    x()\n"
         "  File \"/c/scripts-in-use/0123/rdna2spirv.py\", line 9, in x\n  File \"/a/lib/python3.13/json/decoder.py\", line 355, in raw\nValueError: no",
         CodeRef::Kind::Script, "rdna2spirv.py", 9},
        {"rdna2spirv.py is changed; old_maker.py, line 3, maker.pyc, line 4", CodeRef::Kind::Script, "rdna2spirv.py", 0},
        {"cs_light was made by maker.py", CodeRef::Kind::Shader, "cs_light", 0},
        {"maker.py, line x", CodeRef::Kind::Script, "maker.py", 0},
        {"maker.py, line 99999999999999999999999", CodeRef::Kind::Script, "maker.py", 0},
        {".py, line 1", CodeRef::Kind::None, "", 0},
        {"[rt] the builtin library is there; GTA6RT_NOT_KNOWN is not read", CodeRef::Kind::None, "", 0},
        {"program_source:5:5: error: x", CodeRef::Kind::None, "", 0},
        {"library ", CodeRef::Kind::None, "", 0},
        {"", CodeRef::Kind::None, "", 0},
    };
    for (const auto& c : cases) {
        const CodeRef r = code_ref(c.line, known);
        if (r.kind != c.kind || r.name != c.name || r.line != c.at)
            std::printf("  %s\n  -> kind %d \"%s\" line %zu\n", c.line, static_cast<int>(r.kind), r.name.c_str(), r.line);
        CHECK(r.kind == c.kind && r.name == c.name && r.line == c.at);
    }
    CHECK(code_ref("cs_light GTA6RT_GPU", {}).kind == CodeRef::Kind::Setting);
}

static void commands() {
    using Kind = ConsoleCommand::Kind;
    struct {
        const char* typed;
        Kind kind;
        const char *name, *value;
    } const cases[] = {
        {"", Kind::Nothing, "", ""},
        {"   ", Kind::Nothing, "", ""},
        {"help", Kind::Help, "", ""},
        {" ? ", Kind::Help, "", ""},
        {"set GTA6RT_GPU metal", Kind::Set, "GTA6RT_GPU", "metal"},
        {"Set GTA6RT_GPU = metal ", Kind::Set, "GTA6RT_GPU", "metal"},
        {"set GTA6RT_GPU=metal", Kind::Set, "GTA6RT_GPU", "metal"},
        {"GTA6RT_GPU=metal", Kind::Set, "GTA6RT_GPU", "metal"},
        {"GTA6RT_GPU = a = b", Kind::Set, "GTA6RT_GPU", "a = b"},
        {"set GTA6RT_GPU", Kind::Set, "GTA6RT_GPU", ""},
        {"set", Kind::Set, "", ""},
        {"unset GTA6RT_GPU", Kind::Unset, "GTA6RT_GPU", ""},
        {"settings", Kind::Settings, "", ""},
        {"names  cb_abort", Kind::Names, "cb_abort", ""},
        {"code cs_light", Kind::Code, "cs_light", ""},
        {"CODE", Kind::Code, "", ""},
        {"check", Kind::Check, "", ""},
        {"missing", Kind::Missing, "", ""},
        {"clear", Kind::Clear, "", ""},
        {"copy", Kind::Copy, "", ""},
        {"GTA6RT_GPU", Kind::Unknown, "GTA6RT_GPU", ""},
        {"rm -rf /", Kind::Unknown, "rm -rf /", ""},
    };
    for (const auto& c : cases) {
        const ConsoleCommand r = parse_command(c.typed);
        if (r.kind != c.kind || r.name != c.name || r.value != c.value)
            std::printf("  \"%s\" -> kind %d \"%s\" \"%s\"\n", c.typed, static_cast<int>(r.kind), r.name.c_str(), r.value.c_str());
        CHECK(r.kind == c.kind && r.name == c.name && r.value == c.value);
    }
}

static void suggestions() {
    using Names = std::vector<std::string>;
    const Names settings = {"GTA6RT_GPU", "GTA6RT_METAL_CB_ABORT_MS", "GTA6RT_METAL_CB_BUDGET_MS", "LEONIDA_PRESENT_UNCAP"}, codes = {"builtin", "cs_light", "ps_light"};
    const auto may = [&](std::string_view typed, size_t limit = 10) { return completions(typed, settings, codes, limit); };
    CHECK(may("").size() == 10 && may("").front() == "help" && may("", 3).size() == 3);
    CHECK((may("se") == Names{"set ", "settings"}) && (may("set") == Names{"settings"}) && may("SETT") == Names{"settings"});
    CHECK((may("GTA6RT_METAL") == Names{"GTA6RT_METAL_CB_ABORT_MS = ", "GTA6RT_METAL_CB_BUDGET_MS = "}));
    CHECK((may("set cb_a") == Names{"set GTA6RT_METAL_CB_ABORT_MS = "}) && (may("set ", 2) == Names{"set GTA6RT_GPU = ", "set GTA6RT_METAL_CB_ABORT_MS = "}));
    CHECK(may("set GTA6RT_GPU = ").empty() && may("set GTA6RT_GPU ").empty() && may("GTA6RT_GPU=").empty() && may("set GTA6RT_GPU=").empty());
    CHECK((may("unset gpu") == Names{"unset GTA6RT_GPU"}) && may("unset GTA6RT_GPU").empty());
    CHECK((may("code light") == Names{"code cs_light", "code ps_light"}) && (may("code ps") == Names{"code ps_light"}) && may("code cs_light").empty());
    CHECK(may("help me").empty() && may("nothing").empty() && may("names GPU").empty());

    const Names n = {"b_water", "Water_a", "c", "water"};
    CHECK((matching(n, "water", 9) == Names{"Water_a", "water", "b_water"}) && (matching(n, "WATER", 2) == Names{"Water_a", "water"}));
    CHECK((matching(n, "", 3) == Names{"b_water", "Water_a", "c"}) && matching(n, "x", 9).empty() && matching(n, "water", 0).empty() && matching({}, "", 9).empty());
}

int main(int argc, char** argv) {
    g_dir = fs::temp_directory_path() / ("code-edits-test-" + std::to_string(::getpid()));
    fs::remove_all(g_dir);
    fs::create_directories(g_dir);
    settings_text();
    names_in_a_program(argc > 0 && fs::exists(argv[0]) ? argv[0] : nullptr);
    const fs::path manifest = shader_folder();
    shader_store(manifest);
    changes(manifest);
    scripts();
    compiler_messages();
    console_lines();
    commands();
    suggestions();
    fs::remove_all(g_dir);
    std::printf("code_edits_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
