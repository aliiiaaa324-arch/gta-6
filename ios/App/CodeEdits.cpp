#include "CodeEdits.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

#include "../../d3d12_metal/src/msl_text.h"

namespace fs = std::filesystem;

namespace via::app {
namespace {

constexpr std::string_view kSettingPrefixes[] = {"GTA6RT_", "LEONIDA_", "PORTBETA_", "MVK_CONFIG_"};

bool name_char(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
bool blank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && blank(s.front())) s.remove_prefix(1);
    while (!s.empty() && blank(s.back())) s.remove_suffix(1);
    return s;
}

template <class F> void each_line(std::string_view text, F&& f) {
    while (!text.empty()) {
        const size_t end = text.find('\n');
        f(text.substr(0, end));
        if (end == std::string_view::npos) return;
        text.remove_prefix(end + 1);
    }
}

std::vector<std::string> columns_of(std::string_view line) {
    std::vector<std::string> out;
    for (;;) {
        const size_t tab = line.find('\t');
        out.emplace_back(line.substr(0, tab));
        if (tab == std::string_view::npos) return out;
        line.remove_prefix(tab + 1);
    }
}

std::string joined(const std::vector<std::string>& columns) {
    std::string out;
    for (const std::string& c : columns) out += (out.empty() && &c == &columns.front() ? "" : "\t") + c;
    return out;
}

// The part of a settings line that counts: a '#' at its start or after a space begins a remark.
std::string_view without_remark(std::string_view line) {
    for (size_t i = 0; i < line.size(); ++i)
        if (line[i] == '#' && (i == 0 || blank(line[i - 1]))) return line.substr(0, i);
    return line;
}

std::string_view setting_of_line(std::string_view line) {
    line = trimmed(without_remark(line));
    const size_t eq = line.find('=');
    return eq == std::string_view::npos ? std::string_view() : trimmed(line.substr(0, eq));
}

// The known name that is at most three typing mistakes away, or "".
std::string nearest(std::string_view name, const std::vector<std::string>& known) {
    std::string best;
    size_t fewest = 4;
    std::vector<size_t> row;
    for (const std::string& k : known) {
        if (k.size() + 3 < name.size() || name.size() + 3 < k.size()) continue;
        row.resize(k.size() + 1);
        for (size_t j = 0; j <= k.size(); ++j) row[j] = j;
        for (size_t i = 1; i <= name.size(); ++i) {
            size_t diagonal = row[0];
            row[0] = i;
            for (size_t j = 1; j <= k.size(); ++j) {
                const size_t above = row[j];
                row[j] = std::min({above + 1, row[j - 1] + 1, diagonal + (name[i - 1] != k[j - 1])});
                diagonal = above;
            }
        }
        if (row.back() < fewest) fewest = row.back(), best = k;
    }
    return best;
}

bool write_file(const std::string& path, std::string_view text, std::string* error) {
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    const std::string part = path + ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.flush();
        if (!out) {
            if (error) *error = "cannot write " + path + ": " + (ec ? ec.message() : std::strerror(errno));
            fs::remove(part, ec);
            return false;
        }
    }
    fs::rename(part, path, ec);
    if (ec && error) *error = "cannot write " + path + ": " + ec.message();
    return !ec;
}

bool read_file(const std::string& path, std::string* text) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    text->assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

// A file name for any shader name: other characters are replaced, and a hash then keeps two such names apart.
std::string file_name(std::string_view name) {
    std::string safe;
    for (char c : name.substr(0, 80)) safe += std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' ? c : '_';
    return safe == name ? safe : safe + "-" + original_id(name).substr(0, 8);
}

constexpr const char* kKindNames[] = {"program", "shader", "script"};
const char* kind_name(CodeKind k) { return kKindNames[static_cast<int>(k)]; }

}  // namespace

// ---- settings

bool is_setting_name(std::string_view name) {
    if (!std::all_of(name.begin(), name.end(), name_char)) return false;
    return std::any_of(std::begin(kSettingPrefixes), std::end(kSettingPrefixes),
                       [&](std::string_view p) { return name.size() > p.size() && name.starts_with(p); });
}

SettingsText parse_settings(std::string_view text, const std::vector<std::string>& known) {
    SettingsText out;
    size_t no = 0;
    const auto note = [&](bool error, std::string what) { out.notes.push_back({no, 0, error, std::move(what)}); };
    each_line(text, [&](std::string_view line) {
        ++no;
        line = trimmed(without_remark(line));
        if (line.empty()) return;
        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) return note(true, "a setting is written NAME = value");
        const std::string name(trimmed(line.substr(0, eq)));
        std::string_view value = trimmed(line.substr(eq + 1));
        if (value.size() >= 2 && (value.front() == '"' || value.front() == '\'') && value.back() == value.front())
            value = value.substr(1, value.size() - 2);
        if (!is_setting_name(name))
            return note(true, "\"" + name + "\" is not a setting of the engine: their names start with GTA6RT_, LEONIDA_, PORTBETA_ or MVK_CONFIG_");
        if (value.empty()) return note(true, name + " has no value: remove the line to leave the setting alone");
        if (!known.empty() && !std::binary_search(known.begin(), known.end(), name)) {
            const std::string meant = nearest(name, known);
            note(false, "the engine in this app does not read " + name + (meant.empty() ? "" : ": did you mean " + meant + "?"));
        }
        const auto earlier = std::find_if(out.settings.begin(), out.settings.end(), [&](const Setting& s) { return s.name == name; });
        if (earlier != out.settings.end()) {
            note(false, name + " is also set in line " + std::to_string(earlier->line) + ": this value counts");
            out.settings.erase(earlier);
        }
        out.settings.push_back({name, std::string(value), no});
    });
    return out;
}

std::string with_setting(std::string_view text, std::string_view name, std::string_view value) {
    const std::string line = std::string(name) + " = " + std::string(value);
    size_t from = 0, last = std::string_view::npos, last_end = 0;
    each_line(text, [&](std::string_view l) {
        if (setting_of_line(l) == name) last = from, last_end = from + l.size();
        from += l.size() + 1;
    });
    if (last != std::string_view::npos) return std::string(text.substr(0, last)) + line + std::string(text.substr(last_end));
    return std::string(text) + (text.empty() || text.back() == '\n' ? "" : "\n") + line + "\n";
}

std::string without_setting(std::string_view text, std::string_view name) {
    std::string out;
    size_t from = 0;
    each_line(text, [&](std::string_view l) {
        const size_t size = std::min(l.size() + 1, text.size() - from);  // with its newline
        if (setting_of_line(l) != name) out += text.substr(from, size);
        from += size;
    });
    return out;
}

std::vector<std::string> setting_names(std::string_view file) {
    std::vector<std::string> out;
    for (std::string_view prefix : kSettingPrefixes)
        for (size_t at = file.find(prefix); at != std::string_view::npos; at = file.find(prefix, at + 1)) {
            if (at && file[at - 1]) continue;  // a string starts after a zero byte and ends with one
            size_t end = at + prefix.size();
            while (end < file.size() && name_char(file[end])) ++end;
            if (end > at + prefix.size() && end < file.size() && !file[end]) out.emplace_back(file.substr(at, end - at));
        }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

// ---- the shader folder

bool ShaderStore::open(const std::string& manifest, std::string* error) {
    *this = {};
    std::ifstream in(manifest);
    if (!in) {
        if (error) *error = "cannot open " + manifest;
        return false;
    }
    const std::string dir = fs::path(manifest).parent_path().string();
    root_ = dir;
    size_t no = 0;
    for (std::string line; std::getline(in, line);) {
        ++no;
        if (line.empty()) continue;
        if (line[0] == '#') {
            const size_t at = line.find("root=");
            if (at != std::string::npos && line.find('\t') == std::string::npos) {
                const std::string r = line.substr(at + 5);
                root_ = r.starts_with('/') ? r : dir + "/" + r;
            }
            continue;
        }
        const std::vector<std::string> c = columns_of(line);
        if (c.size() < 9) {
            if (error) *error = manifest + ", line " + std::to_string(no) + ": " + std::to_string(c.size()) + " columns";
            *this = {};
            return false;
        }
        const size_t row = rows_.size();
        const auto add = [&](const std::string& name, int column) {
            if (!leonida::msl_text::is_text(c[static_cast<size_t>(column)])) return;
            by_name_.emplace(name, texts_.size());
            texts_.push_back({name, c[2], row, column});
        };
        if (c.size() > 12 && c[10] == "split64" && c[11] != "-") {
            add(c[0] + "/mesh", 11);
            add(c[0] + "/object", 12);
        } else {
            add(c[0], 4);
        }
        by_shader_.emplace(c[0], row);
        rows_.push_back(std::move(line));
    }
    return true;
}

const ShaderText* ShaderStore::find(std::string_view name) const {
    const auto it = by_name_.find(std::string(name));
    return it == by_name_.end() ? nullptr : &texts_[it->second];
}

bool ShaderStore::has_shader(std::string_view name) const { return by_shader_.count(std::string(name)) != 0; }
std::vector<std::string> ShaderStore::row(const ShaderText& t) const { return columns_of(rows_[t.row]); }
std::string ShaderStore::key(const ShaderText& t) const { return row(t)[1]; }
std::string ShaderStore::path(const ShaderText& t) const { return root_ + "/" + row(t)[static_cast<size_t>(t.column)]; }

bool ShaderStore::read(const ShaderText& t, std::string* text, std::string* error) const {
    return leonida::msl_text::read(path(t), *text, error);
}

// ---- the changes

std::string original_id(std::string_view text) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (char c : text) h = (h ^ static_cast<unsigned char>(c)) * 0x100000001b3ull;
    char out[17];
    std::snprintf(out, sizeof out, "%016llx", static_cast<unsigned long long>(h));
    return out;
}

CodeFolder::CodeFolder(std::string dir) : dir_(std::move(dir)) {
    std::string index;
    if (!read_file(dir_ + "/changes.tsv", &index)) return;
    each_line(index, [&](std::string_view line) {
        const std::vector<std::string> c = columns_of(line);
        if (c.size() != 4) return;
        for (CodeKind k : {CodeKind::Program, CodeKind::Shader, CodeKind::Script})
            if (c[0] == kind_name(k)) edits_.push_back({k, c[1], c[2], c[3] == "1"});
    });
}

std::string CodeFolder::settings() const {
    std::string text;
    read_file(dir_ + "/settings.txt", &text);
    return text;
}

bool CodeFolder::save_settings(std::string_view text, std::string* error) { return write_file(dir_ + "/settings.txt", text, error); }

std::string CodeFolder::text_path(CodeKind kind, std::string_view name) const {
    return dir_ + "/" + kind_name(kind) + "s/" + file_name(name) + (kind == CodeKind::Script ? ".txt" : ".metal");
}

const CodeEdit* CodeFolder::find(CodeKind kind, std::string_view name) const {
    const auto it = std::find_if(edits_.begin(), edits_.end(), [&](const CodeEdit& e) { return e.kind == kind && e.name == name; });
    return it == edits_.end() ? nullptr : &*it;
}

bool CodeFolder::read(const CodeEdit& e, std::string* text, std::string* error) const {
    const std::string path = text_path(e.kind, e.name);
    if (read_file(path, text)) return true;
    if (error) *error = "cannot read " + path;
    return false;
}

bool CodeFolder::write_index(std::string* error) const {
    std::string index;
    for (const CodeEdit& e : edits_) index += joined({kind_name(e.kind), e.name, e.base, e.compiles ? "1" : "0"}) + "\n";
    return write_file(dir_ + "/changes.tsv", index, error);
}

bool CodeFolder::save(const CodeEdit& e, std::string_view text, std::string* error) {
    if (e.name.empty() || e.name.find_first_of("\t\n") != std::string::npos) {
        if (error) *error = "a name that cannot be kept";
        return false;
    }
    if (!write_file(text_path(e.kind, e.name), text, error)) return false;
    if (const CodeEdit* old = find(e.kind, e.name)) edits_[static_cast<size_t>(old - edits_.data())] = e;
    else edits_.push_back(e);
    return write_index(error);
}

bool CodeFolder::remove(CodeKind kind, std::string_view name, std::string* error) {
    const CodeEdit* e = find(kind, name);
    if (!e) return true;
    std::error_code ec;
    fs::remove(text_path(kind, name), ec);
    edits_.erase(edits_.begin() + (e - edits_.data()));
    return write_index(error);
}

std::string CodeFolder::left_out(const CodeEdit& e, const Originals& now) const {
    const auto other = [&](const std::string& base) {
        return std::string(base == e.base ? "" : "it was made from another version of this code; open it and save it again");
    };
    if (!e.compiles) return e.kind == CodeKind::Script ? "it cannot run as it is" : "the Metal compiler does not take it as it is";
    std::error_code ec;
    if (!fs::exists(text_path(e.kind, e.name), ec)) return "its text is gone";
    if (e.kind == CodeKind::Program) {
        const char* text = now.program ? now.program(e.name) : nullptr;
        return text ? other(original_id(text)) : "the engine in this app has no such program";
    }
    if (e.kind == CodeKind::Script) {
        const std::string base = now.script ? now.script(e.name) : "";
        return base.empty() ? "this app has no such script" : other(base);
    }
    const ShaderText* t = now.store ? now.store->find(e.name) : nullptr;
    if (!t) return now.store ? "the shader folder has no such shader" : "there is no shader folder with Metal texts";
    return other(now.store->key(*t));
}

CodeFolder::Run CodeFolder::prepare_run(const Originals& now, std::string* error) const {
    Run run;
    for (Setting& s : parse_settings(settings(), {}).settings) run.env.emplace_back(std::move(s.name), std::move(s.value));
    const std::string dir = dir_ + "/run";
    std::error_code ec;
    fs::remove_all(dir, ec);
    for (const CodeEdit& e : edits_) {
        std::string text, why = left_out(e, now);
        if (!why.empty()) run.left_out.push_back(e.name + ": " + why);
        else if (e.kind == CodeKind::Program && read(e, &text, error) && write_file(dir + "/programs/" + e.name + ".metal", text, error)) ++run.programs;
    }
    if (run.programs) run.env.emplace_back("GTA6RT_METAL_PROGRAM_DIR", dir + "/programs");
    if (now.store) {
        const std::string text = overlay(*now.store, &run.shaders, error), path = dir + "/overlay.tsv";
        if (run.shaders && write_file(path, text, error)) run.env.emplace_back("GTA6RT_METAL_SHADER_OVERLAY", path);
        else run.shaders = 0;
    }
    return run;
}

std::string CodeFolder::script_table(const Originals& now, std::string* error) const {
    const std::string dir = dir_ + "/scripts-in-use", path = dir + "/table.tsv";
    std::string table;
    std::error_code ec;
    for (const CodeEdit& e : edits_) {
        std::string text;
        if (e.kind != CodeKind::Script || !left_out(e, now).empty() || !read(e, &text, error)) continue;
        // Its compiled form is kept by the time and size of the file, so another text gets another file, and the same one is left alone.
        const std::string file = original_id(text) + "/" + e.name;
        if (fs::exists(dir + "/" + file, ec) || write_file(dir + "/" + file, text, error)) table += e.name + "\t" + file + "\n";
    }
    if (!table.empty() && !write_file(path, table, error)) table.clear();
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ignored;
        if (table.empty() || (it->path() != path && table.find("\t" + it->path().filename().string() + "/") == std::string::npos)) fs::remove_all(it->path(), ignored);
    }
    return table.empty() ? "" : path;
}

std::string CodeFolder::update_overlay(const ShaderStore& store, std::string* error) const {
    size_t shaders = 0;
    const std::string text = overlay(store, &shaders, error), path = dir_ + "/run/overlay.tsv";
    return write_file(path, text, error) ? path : "";
}

// Writes the changed shaders' texts and returns the manifest that names them.
std::string CodeFolder::overlay(const ShaderStore& store, size_t* shaders, std::string* error) const {
    std::vector<std::pair<size_t, std::vector<std::string>>> rows;  // by their place in the store's manifest
    for (const CodeEdit& e : edits_) {
        std::string text;
        if (e.kind != CodeKind::Shader || !left_out(e, {&store}).empty() || !read(e, &text, error)) continue;
        const ShaderText* t = store.find(e.name);
        // The engine keeps compiled pipelines by the row's key and by the names of the split texts, so both follow the content.
        const std::string file = dir_ + "/run/shaders/" + file_name(e.name) + "." + original_id(text) + ".msl";
        if (!write_file(file, text, error)) continue;
        auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.first == t->row; });
        if (row == rows.end()) row = rows.insert(row, {t->row, store.row(*t)});
        row->second[static_cast<size_t>(t->column)] = file;
        row->second[1] = original_id(row->second[1] + text);
        ++*shaders;
    }
    std::string text = "# shaderc_msl manifest v3, shaders changed in the app; root=" + store.root() + "\n";
    for (const auto& r : rows) text += joined(r.second) + "\n";
    return text;
}

// ---- what the Metal compiler and the console say

namespace {
constexpr std::string_view kSource = "program_source:";

// Reads "12:" at the start of `s`.
size_t number_and_colon(std::string_view& s) {
    size_t n = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), n);
    if (ec != std::errc() || end == s.data() + s.size() || *end != ':') return 0;
    s.remove_prefix(static_cast<size_t>(end - s.data()) + 1);
    return n;
}

// The last place in a script that the text names, as "(NAME.py, line 12)" or as a traceback does: File ".../NAME.py", line 12.
CodeRef script_place(std::string_view text, const KnownCode& known) {
    constexpr std::string_view kEnd = ".py", kLine = ", line ";
    const auto part = [&](size_t at) { return at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) || text[at] == '_'); };
    CodeRef out;
    for (size_t at = text.find(kEnd); known.script && at != std::string_view::npos; at = text.find(kEnd, at + 1)) {
        size_t begin = at, end = at + kEnd.size(), line = 0;
        while (begin && part(begin - 1)) --begin;
        const std::string_view name = text.substr(begin, end - begin);
        if (part(end) || !known.script(name)) continue;
        if (end < text.size() && text[end] == '"') ++end;
        if (text.substr(end).starts_with(kLine)) std::from_chars(text.data() + end + kLine.size(), text.data() + text.size(), line);
        if (line || !out.line) out = {CodeRef::Kind::Script, std::string(name), line};
    }
    return out;
}
}  // namespace

std::vector<CodeNote> compiler_notes(std::string_view message) {
    std::vector<CodeNote> out;
    for (size_t at = message.find(kSource); at != std::string_view::npos; at = message.find(kSource, at + 1)) {
        std::string_view s = message.substr(at + kSource.size());
        s = s.substr(0, s.find('\n'));
        CodeNote n;
        n.line = number_and_colon(s);
        n.column = n.line ? number_and_colon(s) : 0;
        s = trimmed(s);
        n.error = s.starts_with("error:") || s.starts_with("fatal error:");
        if (!n.column || (!n.error && !s.starts_with("warning:"))) continue;
        n.text = trimmed(s.substr(s.find(':') + 1));
        out.push_back(std::move(n));
    }
    return out;
}

CodeRef code_ref(std::string_view line, const KnownCode& known) {
    CodeRef setting, program, shader, script = script_place(line, known);
    if (script.line) return script;
    const size_t source = line.find(kSource);
    std::string_view text = line.substr(0, source), after_library;
    size_t at_line = 0;
    if (source != std::string_view::npos) {
        std::string_view s = line.substr(source + kSource.size());
        at_line = number_and_colon(s);
    }
    std::string_view previous;
    const auto shader_named = [&](std::string_view w) {
        if (!w.empty() && shader.name.empty() && known.shader && known.shader(w)) shader = {CodeRef::Kind::Shader, std::string(w), at_line};
        return !shader.name.empty();
    };
    if (const size_t at = text.rfind("library "); at != std::string_view::npos) {  // the engine names the text that did not compile
        after_library = text.substr(at + 8);
        shader_named(after_library.substr(0, after_library.find_first_of(" :()\"'")));
    }
    while (!text.empty()) {
        const size_t begin = text.find_first_not_of(" \t()[]\"'=;:");
        if (begin == std::string_view::npos) break;
        text.remove_prefix(begin);
        std::string_view word = text.substr(0, text.find_first_of(" \t()[]\"'=;:"));
        text.remove_prefix(word.size());
        while (word.size() > 1 && (word.back() == '.' || word.back() == ',' || word.back() == '!')) word.remove_suffix(1);
        if (is_setting_name(word) && setting.name.empty() && (!known.setting || known.setting(word))) setting = {CodeRef::Kind::Setting, std::string(word), 0};
        if (previous == "program" && program.name.empty() && known.program && known.program(word))
            program = {CodeRef::Kind::Program, std::string(word), at_line};
        previous = word;
        if (shader_named(word)) continue;
        // "vertex,pixel": the two shaders of a pipeline.
        for (size_t comma = word.find(','); comma != std::string_view::npos; comma = word.find(',', comma + 1))
            if (shader_named(word.substr(0, comma)) || shader_named(word.substr(comma + 1))) break;
    }
    for (CodeRef* found : {&shader, &program, &script})
        if (found->kind != CodeRef::Kind::None) return *found;
    return setting;
}

namespace {
constexpr std::pair<std::string_view, ConsoleCommand::Kind> kCommands[] = {
    {"help", ConsoleCommand::Kind::Help},         {"?", ConsoleCommand::Kind::Help},         {"code", ConsoleCommand::Kind::Code},
    {"set", ConsoleCommand::Kind::Set},           {"unset", ConsoleCommand::Kind::Unset},    {"settings", ConsoleCommand::Kind::Settings},
    {"names", ConsoleCommand::Kind::Names},       {"check", ConsoleCommand::Kind::Check},    {"missing", ConsoleCommand::Kind::Missing},
    {"clear", ConsoleCommand::Kind::Clear},       {"copy", ConsoleCommand::Kind::Copy}};

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
std::string lowered(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), lower);
    return out;
}
}  // namespace

ConsoleCommand parse_command(std::string_view typed) {
    using Kind = ConsoleCommand::Kind;
    typed = trimmed(typed);
    if (typed.empty()) return {};
    const auto rest_of = [](std::string_view s, size_t from) { return from >= s.size() ? std::string_view() : trimmed(s.substr(from)); };
    const auto set = [](std::string_view name, std::string_view value) {
        if (value.starts_with('=')) value = trimmed(value.substr(1));
        return ConsoleCommand{Kind::Set, std::string(name), std::string(value)};
    };
    const size_t word_end = std::min(typed.find_first_of(" \t="), typed.size());
    const std::string_view first = typed.substr(0, word_end), rest = rest_of(typed, word_end);
    if (is_setting_name(first) && rest.starts_with('=')) return set(first, rest);
    const std::string word = lowered(first);
    for (const auto& [name, kind] : kCommands) {
        if (word != name) continue;
        if (kind != Kind::Set) return {kind, std::string(rest), {}};
        const size_t end = std::min(rest.find_first_of(" \t="), rest.size());
        return set(rest.substr(0, end), rest_of(rest, end));
    }
    return {Kind::Unknown, std::string(typed), {}};
}

std::vector<std::string> matching(const std::vector<std::string>& names, std::string_view part, size_t limit) {
    std::vector<std::string> first, later;
    const std::string want = lowered(part);
    for (const std::string& n : names) {
        const auto at = std::search(n.begin(), n.end(), want.begin(), want.end(), [](char a, char b) { return lower(a) == b; });
        if (at == n.end() && !want.empty()) continue;
        if (at == n.begin()) first.push_back(n);
        else if (later.size() < limit) later.push_back(n);
        if (first.size() == limit) return first;
    }
    first.insert(first.end(), later.begin(), later.begin() + static_cast<std::ptrdiff_t>(std::min(later.size(), limit - first.size())));
    return first;
}

std::vector<std::string> completions(std::string_view typed, const std::vector<std::string>& settings, const std::vector<std::string>& codes, size_t limit) {
    using Kind = ConsoleCommand::Kind;
    while (!typed.empty() && blank(typed.front())) typed.remove_prefix(1);
    const size_t space = typed.find(' ');
    std::vector<std::string> out;
    const auto add = [&](const std::string& before, const std::vector<std::string>& names, std::string_view part, const char* after) {
        for (const std::string& n : matching(names, part, limit - out.size())) out.push_back(before + n + after);
    };
    if (space == std::string_view::npos) {
        const std::string word = lowered(typed);
        for (const auto& [name, kind] : kCommands) {
            const bool takes_name = kind == Kind::Code || kind == Kind::Set || kind == Kind::Unset || kind == Kind::Names;
            if (out.size() < limit && name != "?" && name != word && name.starts_with(word)) out.push_back(std::string(name) + (takes_name ? " " : ""));
        }
        if (typed.size() > 2) add("", settings, typed, " = ");
        return out;
    }
    const std::string word = lowered(typed.substr(0, space));
    const std::string_view part = trimmed(typed.substr(space));
    if (part.find_first_of(" =") != std::string_view::npos || typed.back() == '=' || (!part.empty() && blank(typed.back()))) return out;
    if (word == "set") add("set ", settings, part, " = ");
    if (word == "unset") add("unset ", settings, part, "");
    if (word == "code") add("code ", codes, part, "");
    std::erase(out, std::string(typed));
    return out;
}

}  // namespace via::app
