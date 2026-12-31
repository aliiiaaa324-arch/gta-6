#pragma once

// The settings that change how the engine runs, as one table. The Settings page, the short list on the Play page and the menu over the
// game draw their rows from it, and engine_environment() is what a run starts with. Nothing is in it that the engine does not read.
//
// Plain C++, no Foundation: tests/options_test.cpp runs on Linux and macOS and in the Simulator.

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace via::app {

struct Option {
    enum class Kind { Choice, Switch, Text };
    struct Value {
        std::string value, label;
    };
    std::string key;
    std::string group;  // the section of the Settings page it is in
    std::string title;
    std::string hint;
    Kind kind = Kind::Choice;
    std::vector<Value> values = {};  // of a Choice; a Switch is "on" or "off"
    std::string usual = {};          // on a fresh install, and what is recommended for the two phones
    bool live = false;               // a running game takes a change at once; the others count from its next start
    bool developer = false;          // only in the developer build
    std::string word = {};           // the title's own setting or number it stands for (host/src/title_graphics.cpp); "" as its value leaves that alone
    std::string variable = {};       // the engine's variable it stands for; "" as its value leaves that unset
};

const std::vector<Option>& options();
const Option& option(const std::string& key);  // of the table
// `value` when the option takes it, else its usual one.
std::string checked_value(const Option& o, const std::string& value);
std::string label_of(const Option& o, const std::string& value);  // "MetalFX", "On", the text itself

using ValueOf = std::function<std::string(const std::string& key)>;

// Values for many of them at once. "boost" puts those of the second, FASTEST, in place of the person's own for as long as it is on.
struct Preset {
    std::string name;
    std::string hint;
    std::vector<std::pair<std::string, std::string>> values;  // what it does not name has its usual value, if it is one of the picture's
};
const std::vector<Preset>& presets();
std::vector<std::pair<std::string, std::string>> all_values(const Preset& p);  // of every option a preset decides
const Preset* preset_in_use(const ValueOf& value_of);                          // null: the person's own mixture

int between_way(const std::string& value);  // the option "between" as the renderer counts it (metal/include/gta6rt_metal/metal_backend.h)

std::string in_force(const std::string& key, const ValueOf& value_of);  // what the engine is to use, "boost" included
std::string title_graphics(const ValueOf& value_of);                    // "lightest;size=360p;people=fewest;..."
// The variables a run starts with; an empty value means that the variable is not set.
std::vector<std::pair<std::string, std::string>> engine_environment(const ValueOf& value_of);

}  // namespace via::app
