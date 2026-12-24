#include "Options.h"

#include <algorithm>
#include <stdexcept>

namespace via::app {

namespace {
using Kind = Option::Kind;
constexpr size_t kNameLength = 15;  // of a player's name (shims_gdk/src/xgameruntime_user.cpp)
}  // namespace

const std::vector<Option>& options() {
    static const std::vector<Option> table = {
        {.key = "fps", .group = "Picture", .title = "Frame rate",
         .hint = "Steady finds the highest rate the phone keeps up with, from 15 to 60, and shows every frame equally long. 30 never goes above it and keeps the phone cooler. Max shows a frame as soon as it is ready: more of them, but uneven. None makes a slow frame faster.",
         .values = {{"steady", "Steady"}, {"30", "30"}, {"max", "Max"}}, .usual = "steady", .quick = true, .live = true},
        {.key = "graphics", .group = "Picture", .title = "Game graphics",
         .hint = "The game's own settings. Lightest is the fastest and freezes least: half the picture's size before it is scaled up, short distances, low shadows, light and water. Light cuts only what costs most. If something looks or runs wrong, try Own.",
         .values = {{"lightest", "Lightest"}, {"light", "Light"}, {"game", "Own"}}, .usual = "lightest", .quick = true, .live = true},
        {.key = "upscaler", .group = "Picture", .title = "Upscaling",
         .hint = "The game draws a smaller picture, and this makes it as large as the screen. MetalFX uses the frames before it and is the sharpest, Light uses one frame, Simple costs the least.",
         .values = {{"metalfx-temporal", "MetalFX"}, {"metalfx-spatial", "Light"}, {"bilinear", "Simple"}}, .usual = "metalfx-temporal", .quick = true},
        {.key = "hud", .group = "Picture", .title = "Statistics",
         .hint = "Over the game: the frame rate, or everything the engine and the app measure.",
         .values = {{"off", "Off"}, {"fps", "FPS"}, {"full", "Full"}}, .usual = "fps", .quick = true, .live = true},
        {.key = "unready", .group = "Picture", .title = "Shaders that are not ready",
         .hint = "What the game needs is made while it runs. Leave out: the picture goes on without what needs them. Wait: it stands still until they are ready.",
         .values = {{"compute", "Leave out"}, {"all", "Wait"}}, .usual = "compute"},
        {.key = "sound", .group = "Game", .title = "Sound", .hint = "Off also saves the work of decoding it.", .kind = Kind::Switch, .usual = "on", .quick = true},
        {.key = "vibration", .group = "Game", .title = "Vibration", .hint = "Of a connected controller.", .kind = Kind::Switch, .usual = "on"},
        {.key = "name", .group = "Game", .title = "Player name", .hint = "What the game is told: up to 15 plain letters, digits and signs.", .kind = Kind::Text, .usual = "Player"},
        {.key = "awake", .group = "Phone", .title = "Keep the screen on", .hint = "While the game is open.", .kind = Kind::Switch, .usual = "on"},
        {.key = "arguments", .group = "Developer", .title = "Command line", .hint = "Words the game's program is started with.", .kind = Kind::Text, .developer = true},
        {.key = "log", .group = "Developer", .title = "Engine log", .hint = "How much the engine writes. Debug and Trace make it slower.",
         .values = {{"error", "Errors"}, {"warn", "Warnings"}, {"info", "Usual"}, {"debug", "Debug"}, {"trace", "Trace"}}, .usual = "info", .developer = true},
    };
    return table;
}

const Option& option(const std::string& key) {
    const auto it = std::find_if(options().begin(), options().end(), [&](const Option& o) { return o.key == key; });
    if (it == options().end()) throw std::out_of_range("no option " + key);
    return *it;
}

std::string checked_value(const Option& o, const std::string& value) {
    bool good = false;
    switch (o.kind) {
        case Kind::Choice: good = std::any_of(o.values.begin(), o.values.end(), [&](const Option::Value& v) { return v.value == value; }); break;
        case Kind::Switch: good = value == "on" || value == "off"; break;
        case Kind::Text:
            good = std::all_of(value.begin(), value.end(), [](unsigned char c) { return c >= 0x20 && c < 0x7f; });
            if (o.key == "name") good = good && !value.empty() && value.size() <= kNameLength;
            break;
    }
    return good ? value : o.usual;
}

std::string label_of(const Option& o, const std::string& value) {
    if (o.kind == Kind::Switch) return value == "on" ? "On" : "Off";
    for (const Option::Value& v : o.values)
        if (v.value == value) return v.label;
    return value;
}

std::vector<std::pair<std::string, std::string>> engine_environment(const ValueOf& value_of) {
    const auto value = [&](const char* key) { return checked_value(option(key), value_of(key)); };
    const std::string fps = value("fps");
    return {
        {"LEONIDA_PRESENT_UNCAP", fps == "max" ? "1" : "0"},
        {"PORTBETA_TARGET_FPS", fps == "max" ? "" : fps},
        {"GTA6RT_TITLE_GRAPHICS", value("graphics")},
        {"GTA6RT_UPSCALER", value("upscaler")},
        {"PORTBETA_HUD", value("hud")},
        {"GTA6RT_METAL_SHADER_WAIT", value("unready")},
        {"GTA6RT_AUDIO", value("sound")},
        {"GTA6RT_RUMBLE", value("vibration") == "on" ? "1" : "0"},
        {"LEONIDA_GAMERTAG", value("name")},
        {"PORTBETA_TITLE_ARGS", value("arguments")},
        {"GTA6RT_LOG_LEVEL", value("log")},
    };
}

}  // namespace via::app
