#import "CodeDesk.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <unistd.h>

#include <algorithm>
#include <map>
#include <memory>
#include <set>

#include "AppName.h"
#import "DeviceFacts.h"
#import "DeviceInfo.h"
#import "EngineBridge.h"
#import "LogBuffer.h"
#import "Shaders.h"

#include "PythonHost.h"

using namespace via::app;
using Kind = CodeRef::Kind;

NSNotificationName const VIaCodeDeskDidChange = @"VIaCodeDeskDidChange";

namespace {

struct Program {
    const char *about, *text;
    int language, fast_math;
};

// What the settings' text holds before anything is set. A name is uncommented by taking the first # away.
constexpr const char kSettingsHelp[] =
    "# Engine settings, one in a line:  NAME = value\n"
    "# A # starts a remark. They count from the next start of the game;\n"
    "# if it ran since the app was opened, close the app first.\n"
    "# In the console, \"names TEXT\" finds the names the engine reads.\n"
    "\n"
    "# GTA6RT_GPU = metal                     # the renderer: metal or vulkan\n"
    "# GTA6RT_METAL_GPU_ERRORS = continue     # go on after an error of the GPU\n"
    "# GTA6RT_METAL_CB_BUDGET_MS = 1500       # name GPU work that takes longer\n"
    "# GTA6RT_METAL_CB_ABORT_MS = 20000       # end the run when GPU work hangs\n"
    "# GTA6RT_METAL_FOOTPRINT_CAP_MB = 10000  # end the run above this memory\n"
    "# GTA6RT_METAL_COMPILE_THREADS = 4       # threads that compile shaders\n"
    "# GTA6RT_METAL_RAYTRACING = 1            # build ray-tracing structures\n"
    "# GTA6RT_AUDIO = on                      # sound: on, null or off\n";

NSString* EditsFolder() {
    NSString* support = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES).firstObject;
    return [support stringByAppendingPathComponent:@"PortBeta/code"];
}

struct Script {
    std::string about, id;  // read when they are asked for
};

using Texts = std::vector<std::pair<CodeRef, std::string>>;

NSString* ScriptPath(const std::string& name) { return [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:[@"python/tools" stringByAppendingPathComponent:ns_of(name)]]; }

bool ReadScript(const std::string& name, std::string* text) {
    NSData* file = [NSData dataWithContentsOfFile:ScriptPath(name)];
    text->assign(static_cast<const char*>(file.bytes), file.length);
    return file != nil;
}

// The first line of its own description.
std::string AboutScript(const std::string& text) {
    constexpr std::string_view kQuotes = "\"\"\"";
    const size_t begin = text.find(kQuotes), from = begin + kQuotes.size();
    if (begin == std::string::npos || begin > 400) return "";
    return text.substr(from, std::min(text.find('\n', from), text.find(kQuotes, from)) - from);
}

CodeKind KindOf(const CodeRef& ref) { return ref.kind == Kind::Program ? CodeKind::Program : ref.kind == Kind::Script ? CodeKind::Script : CodeKind::Shader; }
Kind RefKind(CodeKind k) { return k == CodeKind::Program ? Kind::Program : k == CodeKind::Script ? Kind::Script : Kind::Shader; }
const std::string& FileName(const CodeRef& ref) {  // in a letter and in a fix
    static const std::string settings = "settings";
    return ref.kind == Kind::Setting ? settings : ref.name;
}

CodeCheck check_script(const std::string& text, const std::string& name) {
    CodeCheck out;
    out.problem = VIaStartPython();
    const CFTimeInterval started = CACurrentMediaTime();
    std::vector<via::ScriptNote> notes;
    if (!out.problem.empty() || !via::python_check(text, name, notes, out.problem)) return out;
    for (const via::ScriptNote& n : notes) out.notes.push_back({n.line, n.column, n.error, n.text});
    out.ok = std::none_of(notes.begin(), notes.end(), [](const via::ScriptNote& n) { return n.error; });
    out.millis = (CACurrentMediaTime() - started) * 1000;
    return out;
}

// Where the engine looks for the texts (host/src/ios_metal_route.h, metal_manifest).
std::string ManifestBeside(NSString* shaderDir) {
    return std_of([shaderDir.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"metal/runs/main/manifest.tsv"]);
}

}  // namespace

CodeCheck via::app::compile_code(const std::string& text, int language, bool fast_math, const std::string& original) {
    CodeCheck out;
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (!device) {
        out.problem = "this device gave the app no GPU, so nothing can be compiled";
        return out;
    }
    MTLCompileOptions* options = [MTLCompileOptions new];
    if (language == 30) options.languageVersion = MTLLanguageVersion3_0;
    if (language == 31) options.languageVersion = MTLLanguageVersion3_1;
    options.mathMode = fast_math ? MTLMathModeFast : MTLMathModeSafe;
    const auto library = [&](const std::string& source, NSError** error) -> id<MTLLibrary> {
        NSString* s = [[NSString alloc] initWithBytes:source.data() length:source.size() encoding:NSUTF8StringEncoding];
        return s ? [device newLibraryWithSource:s options:options error:error] : nil;
    };
    NSError* error = nil;
    const CFTimeInterval started = CACurrentMediaTime();
    id<MTLLibrary> lib = library(text, &error);
    out.millis = (CACurrentMediaTime() - started) * 1000;
    const std::string message = error ? std_of(error.localizedDescription) : std::string();
    out.notes = compiler_notes(message);
    if (!lib) {
        if (std::none_of(out.notes.begin(), out.notes.end(), [](const CodeNote& n) { return n.error; }))
            out.problem = message.empty() ? "the compiler refused the text without saying why" : message;
        return out;
    }
    if (id<MTLLibrary> before = text == original ? nil : library(original, nil))
        for (NSString* name in before.functionNames)
            if (![lib.functionNames containsObject:name]) {
                out.problem = "the function " + std_of(name) + " is gone: the engine asks for it by that name";
                return out;
            }
    // The compiler's second half, which makes the GPU's own code, refuses some kernels that the first half takes.
    for (NSString* name in lib.functionNames) {
        id<MTLFunction> f = [lib newFunctionWithName:name];
        if (f.functionType != MTLFunctionTypeKernel || f.functionConstantsDictionary.count) continue;
        NSError* why = nil;
        if ([device newComputePipelineStateWithFunction:f error:&why]) continue;
        out.problem = "the kernel " + std_of(name) + " compiles, but this GPU does not take it: " + std_of(why.localizedDescription ?: @"no reason given");
        return out;
    }
    out.ok = true;
    return out;
}

@implementation VIaCodeDesk {
    std::unique_ptr<CodeFolder> _folder;
    std::map<std::string, Program> _programs;
    std::map<std::string, Script> _scripts;
    std::map<std::pair<Kind, std::string>, CodeChanges> _changes;
    std::vector<std::string> _settingNames, _programNames, _shaderNames, _scriptNames;
    std::shared_ptr<const ShaderStore> _store;  // null: none, or not read yet
    NSString* _shaderDir;
    NSString* _shaderNote;
    dispatch_queue_t _work;
    std::set<std::string> _given;  // the variables of the last run
    BOOL _ran;
}

+ (instancetype)shared {
    static VIaCodeDesk* desk;
    static dispatch_once_t once;
    dispatch_once(&once, ^{ desk = [VIaCodeDesk new]; });
    return desk;
}

- (instancetype)init {
    if (!(self = [super init])) return nil;
    _folder = std::make_unique<CodeFolder>(std_of(EditsFolder()));
    _work = dispatch_queue_create("via.code", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    _shaderNote = @"No game folder is chosen, so there are no shaders to show.";
    if (gta6rt_metal_own_program) {
        const char *name = nullptr, *about = nullptr;
        Program p{};
        for (int i = 0; (p.text = gta6rt_metal_own_program(i, &name, &about, &p.language, &p.fast_math)); ++i) {
            p.about = about;
            _programs[name] = p;
        }
        for (const auto& [n, _] : _programs) _programNames.push_back(n);
    }
    // scripts.py runs before the changed texts are looked at, so it is always the app's own.
    for (NSString* file in [NSFileManager.defaultManager contentsOfDirectoryAtPath:ScriptPath("") error:nil])
        if ([file.pathExtension isEqualToString:@"py"] && ![file isEqualToString:@"scripts.py"]) _scripts[std_of(file)] = {};
    for (const auto& [n, _] : _scripts) _scriptNames.push_back(n);
    dispatch_async(_work, ^{
        NSData* file = [NSData dataWithContentsOfFile:NSBundle.mainBundle.executablePath options:NSDataReadingMappedAlways error:nil];
        const std::vector<std::string> names = setting_names({static_cast<const char*>(file.bytes), file.length});
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_settingNames = names;
            [self changed];
        });
    });
    return self;
}

- (void)changed {
    _changes.clear();
    [NSNotificationCenter.defaultCenter postNotificationName:VIaCodeDeskDidChange object:nil];
}

// ---- the shader folder

static std::shared_ptr<const ShaderStore> OpenStore(NSString* shaderDir, std::string* error) {
    auto store = std::make_shared<ShaderStore>();
    return store->open(ManifestBeside(shaderDir), error) ? store : nullptr;
}

- (void)useShaderFolder:(NSString*)shaderDir {
    const BOOL again = _store && [_shaderDir isEqualToString:shaderDir];  // it has more of them now
    _shaderDir = shaderDir.length ? [shaderDir copy] : nil;
    if (!again) {
        _store = nullptr;
        _shaderNames.clear();
    }
    if (!_shaderDir) {
        _shaderNote = @"The game's shaders are not prepared (Setup page).";
    } else if (![NSFileManager.defaultManager fileExistsAtPath:@(ManifestBeside(_shaderDir).c_str())]) {
        _shaderNote = @"The translated shaders in the game folder have no Metal texts (apple/metal), so there is no code to show.";
    } else {
        if (!again) _shaderNote = @"Reading the list of shaders...";
        NSString* dir = _shaderDir;
        dispatch_async(_work, ^{
            std::string error;
            std::shared_ptr<const ShaderStore> store = OpenStore(dir, &error);
            dispatch_async(dispatch_get_main_queue(), ^{
                if (![self->_shaderDir isEqualToString:dir]) return;  // another folder by now
                [self tookStore:store error:error];
            });
        });
    }
    [self changed];
}

- (void)tookStore:(std::shared_ptr<const ShaderStore>)store error:(const std::string&)error {
    _store = store;
    _shaderNames.clear();
    if (store) {
        for (const ShaderText& t : store->texts()) _shaderNames.push_back(t.name);
        _shaderNote = [NSString stringWithFormat:@"%zu are ready", _shaderNames.size()];
    } else {
        _shaderNote = ns_of(error);
        [VIaLog error:@"The list of shaders cannot be read: %@", _shaderNote];
    }
    [self changed];
}

- (NSString*)shaderNote { return _shaderNote; }

// ---- names

- (const std::vector<std::string>&)settingNames { return _settingNames; }
- (const std::vector<std::string>&)programNames { return _programNames; }
- (const std::vector<std::string>&)shaderNames { return _shaderNames; }
- (const std::vector<std::string>&)scriptNames { return _scriptNames; }
- (std::vector<std::string>)codeNames {
    std::vector<std::string> all = _scriptNames;
    for (const auto* names : {&_programNames, &_shaderNames}) all.insert(all.end(), names->begin(), names->end());
    return all;
}

- (KnownCode)known {
    return {[self](std::string_view w) { return std::binary_search(self->_settingNames.begin(), self->_settingNames.end(), w); },
            [self](std::string_view w) { return self->_programs.count(std::string(w)) != 0; },
            [self](std::string_view w) { return self->_store && (self->_store->find(w) || self->_store->has_shader(w)); },
            [self](std::string_view w) { return self->_scripts.count(std::string(w)) != 0; }};
}

- (CodeRef)codeNamed:(const std::string&)name {
    if (name == FileName({Kind::Setting, "", 0})) return {Kind::Setting, "", 0};
    const KnownCode known = [self known];
    for (const std::string& n : {name, name.substr(name.rfind('/') + 1)}) {
        if (known.script(n)) return {Kind::Script, n, 0};
        if (known.program(n)) return {Kind::Program, n, 0};
        if (known.shader(n)) return {Kind::Shader, n, 0};
    }
    return {};
}

- (std::string)aboutCode:(const CodeRef&)ref {
    if (ref.kind == Kind::Program) {
        const auto p = _programs.find(ref.name);
        return p == _programs.end() ? "" : p->second.about;
    }
    if (ref.kind == Kind::Script) return [self script:ref.name].about;
    const ShaderText* t = ref.kind == Kind::Shader && _store ? _store->find(ref.name) : nullptr;
    if (!t) return "";
    static const std::map<std::string, const char*> kStages = {{"cs", "Compute shader"}, {"vs", "Vertex shader"}, {"ps", "Pixel shader"},
                                                               {"ms", "Mesh shader"},    {"as", "Object shader"}, {"gs", "Geometry shader"}};
    const auto stage = kStages.find(t->stage);
    return stage == kStages.end() ? t->stage : stage->second;
}

// ---- texts

- (Script)script:(const std::string&)name {
    const auto s = _scripts.find(name);
    if (s == _scripts.end()) return {};
    std::string text;
    if (s->second.id.empty() && ReadScript(name, &text)) s->second = {AboutScript(text), original_id(text)};
    return s->second;
}

- (Originals)originals {
    return {_store.get(),
            [self](const std::string& name) -> const char* {
                const auto p = self->_programs.find(name);
                return p == self->_programs.end() ? nullptr : p->second.text;
            },
            [self](const std::string& name) { return [self script:name].id; }};
}

- (CodeState)stateOf:(const CodeRef&)ref {
    if (ref.kind == Kind::Setting) return {!self.settings.empty(), ""};
    const CodeEdit* e = _folder->find(KindOf(ref), ref.name);
    return e ? CodeState{true, _folder->left_out(*e, self.originals)} : CodeState{};
}

- (std::vector<CodeRef>)changedCode {
    std::vector<CodeRef> out;
    for (const CodeEdit& e : _folder->edits()) out.push_back({RefKind(e.kind), e.name, 0});
    std::stable_partition(out.begin(), out.end(), [](const CodeRef& r) { return r.kind == Kind::Script; });
    return out;
}

- (const CodeChanges&)changesOf:(const CodeRef&)ref {
    const auto [at, fresh] = _changes.try_emplace({ref.kind, ref.name});
    std::string before, now, error;
    if (fresh && [self readOriginal:ref text:&before error:&error] && [self readCurrent:ref text:&now error:&error]) at->second = changes_between(before, now);
    return at->second;
}

- (std::vector<Setting>)settings { return parse_settings(_folder->settings(), {}).settings; }

- (BOOL)readOriginal:(const CodeRef&)ref text:(std::string*)text error:(std::string*)error {
    if (ref.kind == Kind::Setting) {
        *text = kSettingsHelp;
        return YES;
    }
    if (ref.kind == Kind::Script) {
        const bool ok = _scripts.count(ref.name) && ReadScript(ref.name, text);
        if (!ok) *error = "this app has no script " + ref.name;
        return ok;
    }
    if (ref.kind == Kind::Program) {
        const char* own = self.originals.program(ref.name);
        if (own) *text = own;
        else *error = "the engine in this app has no program " + ref.name;
        return own != nullptr;
    }
    const ShaderText* t = _store ? _store->find(ref.name) : nullptr;
    if (!t) *error = "the game folder has no shader " + ref.name;
    return t && _store->read(*t, text, error);
}

- (BOOL)readCurrent:(const CodeRef&)ref text:(std::string*)text error:(std::string*)error {
    if (ref.kind == Kind::Setting) {
        *text = _folder->settings();
        return !text->empty() || [self readOriginal:ref text:text error:error];
    }
    const CodeEdit* e = _folder->find(KindOf(ref), ref.name);
    return e ? _folder->read(*e, text, error) : [self readOriginal:ref text:text error:error];
}

- (void)check:(const CodeRef&)ref text:(std::string)text done:(void (^)(const CodeCheck&))done {
    CodeCheck out;
    std::string original;
    if (ref.kind == Kind::Setting) {
        out.notes = parse_settings(text, _settingNames).notes;
        out.ok = std::none_of(out.notes.begin(), out.notes.end(), [](const CodeNote& n) { return n.error; });
    } else if ([self readOriginal:ref text:&original error:&out.problem]) {
        // The engine compiles the shaders of the folder with these two (d3d12_metal/src/metal_shaders.cpp, load_text_locked).
        const Program p = ref.kind == Kind::Program ? _programs[ref.name] : Program{nullptr, nullptr, 31, 1};
        const CodeRef code = ref;
        dispatch_async(_work, ^{
            const CodeCheck result = code.kind == Kind::Script ? check_script(text, code.name) : compile_code(text, p.language, p.fast_math != 0, original);
            dispatch_async(dispatch_get_main_queue(), ^{ done(result); });
        });
        return;
    }
    dispatch_async(dispatch_get_main_queue(), ^{ done(out); });
}

- (void)logCheck:(const CodeCheck&)c of:(const CodeRef&)ref {
    NSString* what = ref.kind == Kind::Program ? @"program" : ref.kind == Kind::Script ? @"script" : @"library";
    for (const CodeNote& n : c.notes) {
        NSString* text = ref.kind == Kind::Setting ? [NSString stringWithFormat:@"engine settings, line %zu: %@", n.line, ns_of(n.text)]
                       : ref.kind == Kind::Script  ? [NSString stringWithFormat:@"%@ (%@, line %zu)", ns_of(n.text), ns_of(ref.name), n.line]
                                                   : [NSString stringWithFormat:@"%@ %@: program_source:%zu:%zu: %@: %@", what, ns_of(ref.name), n.line, n.column, n.error ? @"error" : @"warning", ns_of(n.text)];
        if (n.error) [VIaLog error:@"%@", text];
        else [VIaLog warn:@"%@", text];
    }
    if (!c.problem.empty()) [VIaLog error:@"%@ %@: %@", what, ns_of(ref.name), ns_of(c.problem)];
}

- (void)checkChanged {
    const std::vector<CodeRef> all = [self changedCode];
    if (all.empty()) [VIaLog add:@"No code is changed"];
    for (const CodeRef& ref : all) {
        std::string text, original, error;
        if (![self readCurrent:ref text:&text error:&error] || ![self readOriginal:ref text:&original error:&error]) {
            [VIaLog error:@"%@ was not checked: %@", ns_of(ref.name), ns_of(error)];
            continue;
        }
        const CodeRef checked = ref;
        [self check:ref text:text done:^(const CodeCheck& c) {
            [self logCheck:c of:checked];
            if (c.ok) [VIaLog add:checked.kind == Kind::Script ? @"%@ can run (%.0f ms)" : @"%@ compiles on this device (%.0f ms)", ns_of(checked.name), c.millis];
            std::string why;
            if (![self markChecked:checked compiles:c.ok error:&why]) [VIaLog error:@"%@: %@", ns_of(checked.name), ns_of(why)];
        }];
    }
}

- (BOOL)markChecked:(const CodeRef&)ref compiles:(BOOL)compiles error:(std::string*)error {
    const CodeEdit* e = _folder->find(KindOf(ref), ref.name);
    if (!e || e->compiles == !!compiles) return YES;
    CodeEdit now = *e;
    now.compiles = compiles;
    std::string text;
    const bool ok = _folder->read(now, &text, error) && _folder->save(now, text, error);
    [self changed];
    if (ref.kind == Kind::Script) [self useNow:ref.kind said:nil];
    return ok;
}

- (BOOL)save:(const CodeRef&)ref text:(const std::string&)text compiles:(BOOL)compiles error:(std::string*)error {
    bool ok = false;
    std::string original;
    if (ref.kind == Kind::Setting) {
        ok = _folder->save_settings(text, error);
    } else if (ref.kind == Kind::Program || ref.kind == Kind::Script) {
        ok = [self readOriginal:ref text:&original error:error] && _folder->save({KindOf(ref), ref.name, original_id(original), !!compiles}, text, error);
    } else if (const ShaderText* t = _store ? _store->find(ref.name) : nullptr) {
        ok = _folder->save({CodeKind::Shader, ref.name, _store->key(*t), !!compiles}, text, error);
    } else {
        *error = "the game folder has no shader " + ref.name;
    }
    [self changed];
    return ok;
}

- (BOOL)takeBack:(const CodeRef&)ref error:(std::string*)error {
    const bool ok = ref.kind == Kind::Setting ? _folder->save_settings("", error) : _folder->remove(KindOf(ref), ref.name, error);
    [self changed];
    return ok;
}

- (std::string)scriptTable {
    std::string error;
    const std::string table = _folder->script_table(self.originals, &error);
    if (!error.empty()) [VIaLog error:@"A changed script cannot be used: %@", ns_of(error)];
    return table;
}

- (void)takeFixes:(NSString*)message said:(void (^)(NSString*, BOOL))said {
    auto texts = std::make_shared<Texts>();
    for (const CodeFix& fix : fixes_in(std_of(message))) {
        const CodeRef ref = [self codeNamed:fix.name];
        if (ref.kind == Kind::None) return said(fix.name.empty() ? @"The fix does not say which text it is for" : [@"There is no code of this name here: " stringByAppendingString:ns_of(fix.name)], NO);
        const auto same = std::find_if(texts->begin(), texts->end(), [&](const auto& t) { return t.first.kind == ref.kind && t.first.name == ref.name; });
        std::string now, fixed, error;
        if (same != texts->end()) now = same->second;
        else if (![self readCurrent:ref text:&now error:&error]) return said(ns_of(error), NO);
        if (!apply_fix(now, fix, &fixed, &error)) return said([NSString stringWithFormat:@"The fix does not fit into %@: %@", ns_of(FileName(ref)), ns_of(error)], NO);
        if (same != texts->end()) same->second = fixed;
        else texts->emplace_back(ref, fixed);
    }
    if (texts->empty()) return said(@"The copied text has no fix in it. A fix is a block of lines that begin with + and -, under the name of the file.", NO);
    [self checkTexts:texts from:0 said:said];
}

- (void)checkTexts:(std::shared_ptr<const Texts>)texts from:(size_t)i said:(void (^)(NSString*, BOOL))said {
    if (i == texts->size()) return [self saveTexts:*texts said:said];
    const auto& [ref, text] = (*texts)[i];
    const CodeRef checked = ref;
    [self check:ref text:text done:^(const CodeCheck& c) {
        if (c.ok) return [self checkTexts:texts from:i + 1 said:said];
        [self logCheck:c of:checked];
        said([NSString stringWithFormat:@"%@ would not work with this fix, so nothing was changed: %@", ns_of(FileName(checked)),
                                        ns_of(c.problem.empty() && !c.notes.empty() ? c.notes.front().text : c.problem)], NO);
    }];
}

- (void)saveTexts:(const Texts&)texts said:(void (^)(NSString*, BOOL))said {
    NSMutableArray<NSString*>* names = [NSMutableArray new];
    std::set<Kind> kinds;
    std::string error;
    for (const auto& [ref, text] : texts) {
        if (![self save:ref text:text compiles:YES error:&error]) return said([NSString stringWithFormat:@"%@ was not saved: %@", ns_of(FileName(ref)), ns_of(error)], NO);
        [names addObject:ns_of(FileName(ref))];
        kinds.insert(ref.kind);
    }
    NSString* saved = [NSString stringWithFormat:@"The fix is in %@, used %@", [names componentsJoinedByString:@", "], [self whenUsed:texts.front().first.kind]];
    [VIaLog add:@"%@", saved];
    said(saved, YES);
    for (const Kind kind : kinds) [self useNow:kind said:said];
}

- (NSString*)letterAbout:(const CodeRef&)ref text:(NSString*)text saying:(NSString*)message {
    constexpr size_t kAround = 15, kFirst = 120, kLongest = 12000;  // lines, and characters of the changes
    NSString* version = NSBundle.mainBundle.infoDictionary[@"CFBundleShortVersionString"];
    NSMutableString* letter = [NSMutableString stringWithFormat:@VIA_APP_NAME " %@ (" @__DATE__ @" " @__TIME__ @"), %@, iOS %@\n\n%@\n", version, [VIaDeviceInfo modelIdentifier], [VIaDeviceInfo systemVersion], message];
    if (ref.kind == Kind::None) return letter;
    const std::string& name = FileName(ref);
    std::string now = std_of(text), before, error;
    if (!text && ![self readCurrent:ref text:&now error:&error]) return [letter stringByAppendingFormat:@"\n%@: %@\n", ns_of(name), ns_of(error)];
    if (ref.line) [letter appendFormat:@"\n%@, line %zu:\n%@", ns_of(name), ref.line, ns_of(excerpt(now, ref.line, kAround))];
    else [letter appendFormat:@"\n%@, from its first line:\n%@", ns_of(name), ns_of(excerpt(now, 0, kFirst))];
    if (![self readOriginal:ref text:&before error:&error]) return letter;
    const CodeChanges changes = changes_between(before, now);
    if (changes.parts.empty()) return letter;
    std::string diff = as_diff(name, before, now, changes);
    if (diff.size() > kLongest) diff = diff.substr(0, diff.rfind('\n', kLongest)) + "\n...\n";
    [letter appendFormat:@"\nChanged on this phone (%zu lines new, %zu gone):\n%@", changes.added, changes.removed, ns_of(diff)];
    return letter;
}

// ---- a run

- (NSString*)whenUsed:(Kind)kind {
    if (kind == Kind::Script) return @"for the shaders that are made from now on";
    if (_running && kind == Kind::Shader && gta6rt_d3d12_metal_reload_shaders) return @"in the running game";
    return _ran ? @"after the app is closed and opened again" : @"from the next start of the game";
}

- (void)setRunning:(BOOL)running {
    _running = running;
    [self changed];
}

- (void)useNow:(Kind)kind said:(void (^)(NSString*, BOOL))said {
    if (kind == Kind::Script) return [VIaShaders.shared useScripts:said];
    if (kind != Kind::Shader || !_running || !_store || !gta6rt_d3d12_metal_reload_shaders) return;
    const CodeFolder folder = *_folder;
    const std::shared_ptr<const ShaderStore> store = _store;
    dispatch_async(_work, ^{
        std::string error;
        const std::string overlay = folder.update_overlay(*store, &error);
        int shaders = 0, pipelines = -1;
        if (!overlay.empty()) {
            char why[512] = "";
            pipelines = gta6rt_d3d12_metal_reload_shaders(overlay.c_str(), &shaders, why, sizeof why);
            if (pipelines < 0) error = why;
        }
        const BOOL ok = pipelines >= 0;
        NSString* sentence = !ok             ? [@"The running game did not take it: " stringByAppendingString:ns_of(error)]
                             : shaders == 0  ? @"The running game has this text already"
                             : pipelines == 0 ? @"In the running game now. Nothing was drawn with it so far."
                                              : [NSString stringWithFormat:@"In the running game now: %d pipeline%@ made again at the next use", pipelines, pipelines == 1 ? @" is" : @"s are"];
        if (ok) [VIaLog add:@"Changed shaders: %@", sentence];
        else [VIaLog error:@"Changed shaders: %@", sentence];
        dispatch_async(dispatch_get_main_queue(), ^{
            if (said) said(sentence, ok);
        });
    });
}

- (void)listMissing {
    if (!gta6rt_d3d12_metal_left_out) return [VIaLog add:@"This build of the app has no engine, so nothing is drawn"];
    dispatch_async(_work, ^{
        const int n = gta6rt_d3d12_metal_left_out();
        if (n < 0) [VIaLog add:@"The game is not running with the Metal renderer"];
        else if (n == 0) [VIaLog add:@"Nothing was left out in the last 5 seconds. What is drawn wrongly without an error is not known here."];
        else [VIaLog warn:@"Left out in the last 5 seconds: %d. The engine lists them.", n];
    });
}

- (NSString*)prepareRunWithShaderFolder:(NSString*)shaderDir {
    std::string error;
    _ran = _running = YES;
    if (shaderDir.length && !(_store && [_shaderDir isEqualToString:shaderDir])) {
        _shaderDir = [shaderDir copy];
        if (access(ManifestBeside(shaderDir).c_str(), R_OK) == 0) [self tookStore:OpenStore(shaderDir, &error) error:error];
    }
    error.clear();
    const CodeFolder::Run run = _folder->prepare_run(self.originals, &error);
    if (!error.empty()) [VIaLog error:@"A change cannot be handed to the engine: %@", ns_of(error)];
    NSMutableString* lines = [NSMutableString new];
    std::set<std::string> given;
    std::vector<std::pair<std::string, std::string>> env = {{"GTA6RT_METAL_LIVE_SHADERS", "1"}, {"GTA6RT_METAL_LEFT_OUT", "1"}};
    env.insert(env.end(), run.env.begin(), run.env.end());  // later, so that a person's own setting wins
    for (const auto& [name, value] : env) {
        setenv(name.c_str(), value.c_str(), 1);
        given.insert(name);
        [lines appendFormat:@"env: %@=%@\n", ns_of(name), ns_of(value)];
    }
    for (const std::string& name : _given)
        if (!given.count(name)) unsetenv(name.c_str());
    _given = std::move(given);
    for (const std::string& line : run.left_out) {
        [lines appendFormat:@"not used: %@\n", ns_of(line)];
        [VIaLog warn:@"A changed code is not used: %@", ns_of(line)];
    }
    if (run.programs || run.shaders) [VIaLog add:@"Changed code handed to the engine: %zu of its programs, %zu shaders", run.programs, run.shaders];
    return lines;
}
@end
