#pragma once

// The code a person can change on the phone in the developer build, and the folder that keeps the changes (UI/CodeDesk.h is the app's
// side of it).
//
// iOS runs only machine code that was signed with the app, so the app's and the engine's own C++ cannot be replaced there. What is read as
// text can be:
//   settings   the engine's environment variables, one "NAME = value" per line
//   programs   the Metal code the engine brings itself (metal/include/gta6rt_metal/own_programs.h)
//   shaders    the Metal texts of the translated-shader folder (shaderc_msl/tools/batch.py --text), replaced through an overlay manifest
//   scripts    the app's shader translator (ios/ShaderMaker), which makes those texts from the game's shaders
//
// A changed text belongs to the original it was made from. It is left out when that original is a different one by now (a new app, a shader
// folder made again) or when it cannot be used as it is. The game folder is only read.
//
// Plain C++ and POSIX, no Foundation: tests/code_edits_test.cpp runs on Linux and macOS and in the Simulator.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace via::app {

// Something to say about a place in a text. Lines and columns start at 1; column 0 is the whole line.
struct CodeNote {
    size_t line = 0, column = 0;
    bool error = false;
    std::string text;
};

// ---- settings

struct Setting {
    std::string name, value;
    size_t line = 0;
};
struct SettingsText {
    std::vector<Setting> settings;  // in the order of the text; a name appears once, with its last value
    std::vector<CodeNote> notes;
};

bool is_setting_name(std::string_view name);  // one of the engine's, by its prefix; never a variable of iOS
// `known`: what setting_names() found, or empty. A name that is not in it is kept, with a warning.
SettingsText parse_settings(std::string_view text, const std::vector<std::string>& known);
std::string with_setting(std::string_view text, std::string_view name, std::string_view value);  // its line replaced, or a line added
std::string without_setting(std::string_view text, std::string_view name);
// The settings' names a program file holds as strings of their own, which are the ones its code reads. Sorted.
std::vector<std::string> setting_names(std::string_view program_file);

// ---- the shader folder

struct ShaderText {
    std::string name;  // the shader's, with "/mesh" or "/object" behind it where the engine draws it with the two texts of a split mesh shader
    std::string stage;
    size_t row = 0;    // of the manifest
    int column = 0;    // of the row: the one that names the text's file
};

class ShaderStore {
public:
    bool open(const std::string& manifest, std::string* error);
    const std::vector<ShaderText>& texts() const { return texts_; }
    const ShaderText* find(std::string_view name) const;
    bool has_shader(std::string_view name) const;  // a manifest row of that name (without "/mesh")
    std::vector<std::string> row(const ShaderText& t) const;  // its columns
    std::string key(const ShaderText& t) const;               // names the content of the row's texts
    std::string path(const ShaderText& t) const;
    bool read(const ShaderText& t, std::string* text, std::string* error) const;
    const std::string& root() const { return root_; }

private:
    std::string root_;
    std::vector<std::string> rows_;  // as they stand in the manifest: a real one has thousands
    std::vector<ShaderText> texts_;
    std::unordered_map<std::string, size_t> by_name_;    // into texts_
    std::unordered_map<std::string, size_t> by_shader_;  // into rows_
};

// ---- the changes

enum class CodeKind : uint8_t { Program, Shader, Script };

struct CodeEdit {
    CodeKind kind = CodeKind::Shader;
    std::string name;
    std::string base;      // of the original: a shader's key in the manifest, else original_id() of its text
    bool compiles = false; // this phone's Metal compiler took the text; a script can run
};

std::string original_id(std::string_view text);

// The originals as this app and this shader folder have them.
struct Originals {
    const ShaderStore* store = nullptr;                                // null without a shader folder
    std::function<const char*(const std::string&)> program = nullptr;  // the engine's own text, null when it has none of that name
    std::function<std::string(const std::string&)> script = nullptr;   // original_id() of the app's text, "" when it has none of that name
};

class CodeFolder {
public:
    explicit CodeFolder(std::string dir);  // made when something is saved; reads what is there

    std::string settings() const;
    bool save_settings(std::string_view text, std::string* error);

    const std::vector<CodeEdit>& edits() const { return edits_; }
    const CodeEdit* find(CodeKind kind, std::string_view name) const;
    bool read(const CodeEdit& e, std::string* text, std::string* error) const;
    bool save(const CodeEdit& e, std::string_view text, std::string* error);  // in place of an earlier change of the same original
    bool remove(CodeKind kind, std::string_view name, std::string* error);

    // Why a change is not used, or "" when it is.
    std::string left_out(const CodeEdit& e, const Originals& now) const;
    // Writes the texts a run takes, and says which variables tell the engine about them.
    struct Run {
        std::vector<std::pair<std::string, std::string>> env;
        size_t programs = 0, shaders = 0;
        std::vector<std::string> left_out;  // one line for each change that is not taken, with the reason
    };
    Run prepare_run(const Originals& now, std::string* error) const;
    // While the engine runs: the overlay of the changed shaders as they are now, written in place of the one the run began with. Returns
    // its path, or "" after an error. The texts written before stay, the engine may still read them.
    std::string update_overlay(const ShaderStore& store, std::string* error) const;
    // Writes the changed scripts for the shader maker. Returns the file that names them (ShaderMaker/scripts.py, use), or "" when there are
    // none or after an error.
    std::string script_table(const Originals& now, std::string* error) const;

private:
    std::string dir_;
    std::vector<CodeEdit> edits_;
    std::string overlay(const ShaderStore& store, size_t* shaders, std::string* error) const;
    std::string text_path(CodeKind kind, std::string_view name) const;
    bool write_index(std::string* error) const;
};

// ---- what the Metal compiler and the console say

// The errors and warnings of a Metal compiler message ("program_source:12:5: error: ..."), in its order.
std::vector<CodeNote> compiler_notes(std::string_view message);

// The code a line of the console is about, so that it can be opened there.
struct CodeRef {
    enum class Kind : uint8_t { None, Setting, Program, Shader, Script } kind = Kind::None;
    std::string name;
    size_t line = 0;  // 0: not said
};
struct KnownCode {
    std::function<bool(std::string_view)> setting = nullptr, program = nullptr, shader = nullptr, script = nullptr;
};
CodeRef code_ref(std::string_view console_line, const KnownCode& known);

// A line typed into the console.
struct ConsoleCommand {
    enum class Kind : uint8_t { Nothing, Help, Set, Unset, Settings, Names, Code, Check, Missing, Clear, Copy, Unknown } kind = Kind::Nothing;
    std::string name, value;  // what follows the command; for Unknown, what was typed
};
ConsoleCommand parse_command(std::string_view typed);
// What the line may become, each as the whole line: the commands, the settings' names after "set" and "unset", the names of code after
// "code". Names that begin with what was typed come first.
std::vector<std::string> completions(std::string_view typed, const std::vector<std::string>& settings, const std::vector<std::string>& codes, size_t limit);
// The names that hold `part`, whatever its capitals: first those that begin with it, each group in the order of `names`.
std::vector<std::string> matching(const std::vector<std::string>& names, std::string_view part, size_t limit);

}  // namespace via::app
