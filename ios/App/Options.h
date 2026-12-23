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
    std::string group;
    std::string title;
    std::string hint;
    Kind kind = Kind::Choice;
    std::vector<Value> values = {};  // of a Choice; a Switch is "on" or "off"
    std::string usual = {};          // on a fresh install, and what is recommended for the two phones
    bool quick = false;              // also on the Play page
    bool live = false;               // a running game takes a change at once; the others count from its next start
    bool developer = false;          // only in the developer build
};

const std::vector<Option>& options();
const Option& option(const std::string& key);  // of the table
// `value` when the option takes it, else its usual one.
std::string checked_value(const Option& o, const std::string& value);
std::string label_of(const Option& o, const std::string& value);  // "MetalFX", "On", the text itself

using ValueOf = std::function<std::string(const std::string& key)>;
// The variables a run starts with; an empty value means that the variable is not set.
std::vector<std::pair<std::string, std::string>> engine_environment(const ValueOf& value_of);

}  // namespace via::app
