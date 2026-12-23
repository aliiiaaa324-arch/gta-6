#pragma once

// The code a person changes in the developer build (CodeEdits.h): the engine's settings, the Metal programs it brings itself and the
// Metal shaders of the game folder. This keeps the changes in the app's storage, asks this device's Metal compiler about them, and hands
// the ones it takes to the engine: all of them when a run starts, the shaders also while it runs. Main queue only.

#import <Foundation/Foundation.h>

#include "CodeEdits.h"

NS_ASSUME_NONNULL_BEGIN

namespace via::app {

// What the compiler said about a text.
struct CodeCheck {
    bool ok = false;              // the engine will take it
    std::vector<CodeNote> notes;  // at lines of the text; warnings also when it is ok
    std::string problem;          // refused for something no line can be named for
    double millis = 0;
};

// How a text stands. For the settings, `changed` says that some are set.
struct CodeState {
    bool changed = false;
    std::string left_out;  // why a run does not take the change, "" when it does
};

// Compiles a text as the engine will, and looks for what the engine needs from it: every function of the original, and a pipeline of
// every kernel. `language` and `fast_math` as in own_programs.h. Any thread; it takes as long as the compiler does.
CodeCheck compile_code(const std::string& text, int language, bool fast_math, const std::string& original);

}  // namespace via::app

extern NSNotificationName const VIaCodeDeskDidChange;  // on the main queue: a change saved or taken back, the shader folder read

@interface VIaCodeDesk : NSObject
+ (instancetype)shared;

// The folder of the translated shaders (VIaShaders folderFor:), or nil. Its list of Metal texts is read in the background, and again with
// every call.
- (void)useShaderFolder:(nullable NSString*)shaderDir;
@property(nonatomic, readonly) NSString* shaderNote;  // "8123 are ready", or why there are none to show

// A code is named by a CodeRef: Setting (all settings are one text), Program or Shader. These list the names.
- (const std::vector<std::string>&)settingNames;  // those the engine in this app reads; empty until they were found
- (const std::vector<std::string>&)programNames;
- (const std::vector<std::string>&)shaderNames;
- (std::vector<std::string>)codeNames;  // programs, then shaders
- (via::app::KnownCode)known;
- (std::string)aboutCode:(const via::app::CodeRef&)ref;

- (via::app::CodeState)stateOf:(const via::app::CodeRef&)ref;
- (std::vector<via::app::CodeRef>)changedCode;  // programs and shaders
- (std::vector<via::app::Setting>)settings;

- (BOOL)readOriginal:(const via::app::CodeRef&)ref text:(std::string*)text error:(std::string*)error;  // the settings' is a text that explains them
- (BOOL)readCurrent:(const via::app::CodeRef&)ref text:(std::string*)text error:(std::string*)error;   // the change, or else the original
- (void)check:(const via::app::CodeRef&)ref text:(std::string)text done:(void (^)(const via::app::CodeCheck& result))done;
- (void)logCheck:(const via::app::CodeCheck&)result of:(const via::app::CodeRef&)ref;  // in the words the engine would use
- (void)checkChanged;  // every changed code again; what the compiler says goes to the log and counts from then on
- (BOOL)save:(const via::app::CodeRef&)ref text:(const std::string&)text compiles:(BOOL)compiles error:(std::string*)error;
- (BOOL)takeBack:(const via::app::CodeRef&)ref error:(std::string*)error;

// Sets the variables a run starts with (CodeFolder::prepare_run) and returns the lines about them for the run's log. The engine runs from
// then on, until `running` is set to NO.
- (NSString*)prepareRunWithShaderFolder:(nullable NSString*)shaderDir;
@property(nonatomic) BOOL running;
- (NSString*)whenUsed:(via::app::CodeRef::Kind)kind;  // "from the next start of the game", or what else it takes
// Hands the shaders as they are saved now to the running engine. `said` is one sentence about it; `ok` is NO where the engine did not take them.
- (void)useShadersNow:(void (^)(NSString* said, BOOL ok))done;
- (void)listMissing;  // the engine prints what it leaves out of the picture at the moment
@end

NS_ASSUME_NONNULL_END
