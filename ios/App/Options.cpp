#include "Options.h"

#include <algorithm>
#include <stdexcept>

namespace via::app {

namespace {
using Kind = Option::Kind;
constexpr size_t kNameLength = 15;  // of a player's name (shims_gdk/src/xgameruntime_user.cpp)

// The title's own quality settings, each over what "Game graphics" gives it.
Option quality(const char* word, const char* title, const char* hint, std::vector<Option::Value> values) {
    values.insert(values.begin(), {"", "Preset"});
    return {.key = word, .group = "Graphics", .title = title, .hint = hint, .values = std::move(values), .live = true, .word = word};
}
Option levels(const char* word, const char* title, const char* hint, bool ultra = true) {
    std::vector<Option::Value> v = {{"low", "Low"}, {"medium", "Medium"}, {"high", "High"}};
    if (ultra) v.push_back({"ultra", "Ultra"});
    return quality(word, title, hint, std::move(v));
}
Option on_off(const char* word, const char* title, const char* hint) { return quality(word, title, hint, {{"off", "Off"}, {"on", "On"}}); }

// A variable of the engine, for a person who looks for the cause of a fault or tries what is faster.
Option variable(const char* name, const char* title, const char* hint, std::vector<Option::Value> values) {
    values.insert(values.begin(), {"", "Usual"});
    return {.key = name, .group = "Advanced", .title = title, .hint = hint, .values = std::move(values), .variable = name};
}
}  // namespace

const std::vector<Option>& options() {
    static const std::vector<Option> table = {
        {.key = "boost", .group = "Performance", .title = "FPS Boost",
         .hint = "Everything that costs frames at its least, over your own choices below for as long as it is on.", .kind = Kind::Switch, .usual = "off", .live = true},
        {.key = "fps", .group = "Performance", .title = "Frame rate",
         .hint = "Steady finds the highest rate the phone keeps up with and shows every frame equally long. Max has no limit: more frames, less even. 20 and 15 give the processor time to rest.",
         .values = {{"steady", "Steady"}, {"15", "15"}, {"20", "20"}, {"30", "30"}, {"max", "Max"}}, .usual = "steady", .live = true},
        {.key = "pace", .group = "Performance", .title = "Real-time pace", .hint = "Under 15 frames a second the game goes into slow motion. This keeps its speed right.",
         .values = {{"150", "On"}, {"0", "Off"}}, .usual = "150", .variable = "GTA6RT_TITLE_STEP_MS"},
        {.key = "lighter", .group = "Performance", .title = "Lighter when it is slow",
         .hint = "Under 30 frames a second far models get simpler first, then the farthest shadows go. They come back when there is room. A hot phone counts as slow.",
         .values = {{"on", "On"}, {"off", "Off"}}, .usual = "on", .live = true, .word = "lighter"},
        {.key = "response", .group = "Performance", .title = "Button response",
         .hint = "Holds the game from making pictures ahead of the graphics chip, so what you press shows sooner. Quickest waits for each picture "
                 "before the next is begun and can cost frames.",
         .values = {{"0", "Normal"}, {"2", "Quicker"}, {"1", "Quickest"}}, .usual = "0", .live = true, .variable = "GTA6RT_PRESENT_AHEAD"},
        {.key = "rest", .group = "Performance", .title = "Rest the processor",
         .hint = "The engine looks through the game's memory less often, so the processor has less to do. What you press shows a few milliseconds later. Applies at the next start.",
         .values = {{"0", "Off"}, {"1", "On"}}, .usual = "0", .variable = "GTA6RT_METAL_PASS_REST"},
        {.key = "code_cache", .group = "Performance", .title = "Keep translated code",
         .hint = "Keeps the game's code as the phone translated it, so that later starts stutter less. Takes storage, 768 MB at most. "
                 "Experimental: switch it off if the game starts to close.",
         .values = {{"0", "Off"}, {"1", "On"}}, .usual = "0", .variable = "GTA6RT_FEX_CODE_CACHE"},
        {.key = "size", .group = "Performance", .title = "Picture size",
         .hint = "What the game draws before it is made as large as the screen. 270p and 240p are for the fewest milliseconds, blurry, and new: go "
                 "back to 360p if the game does not start.",
         .values = {{"240p", "240p"}, {"270p", "270p"}, {"360p", "360p"}, {"480p", "480p"}, {"540p", "540p"}, {"720p", "720p"}}, .usual = "480p", .word = "size"},
        {.key = "enlarged", .group = "Performance", .title = "Enlarged to", .hint = "What MetalFX makes of that picture. 720p costs less in every frame, 1080p is sharper.",
         .values = {{"720", "720p"}, {"1080", "1080p"}}, .usual = "720", .variable = "GTA6RT_TITLE_LINES"},
        {.key = "menus", .group = "Performance", .title = "Menus and text", .hint = "Of the game itself. 1080p leaves far more memory for the city and shows them larger.",
         .values = {{"1080", "1080p"}, {"1440", "1440p"}, {"2160", "4K"}}, .usual = "1080", .variable = "GTA6RT_TITLE_MENU_LINES"},
        {.key = "textures", .group = "Performance", .title = "Large textures", .hint = "At half their size they take a quarter of the memory. Full is sharper right in front of you.",
         .values = {{"2", "Half"}, {"0", "Full"}}, .usual = "2", .variable = "GTA6RT_METAL_TEXTURE_TRIM"},
        {.key = "people", .group = "Performance", .title = "People", .hint = "In the streets.",
         .values = {{"fewest", "Fewest"}, {"few", "Few"}, {"half", "Half"}, {"all", "All"}}, .usual = "fewest", .live = true, .word = "people"},
        {.key = "cars", .group = "Performance", .title = "Cars", .hint = "Traffic and parked cars.",
         .values = {{"fewest", "Fewest"}, {"few", "Few"}, {"half", "Half"}, {"all", "All"}}, .usual = "fewest", .live = true, .word = "cars"},
        {.key = "sun_shadows", .group = "Performance", .title = "Sun shadows", .hint = "Near keeps those around you.",
         .values = {{"off", "Off"}, {"near", "Near"}, {"all", "All"}}, .usual = "all", .live = true, .word = "sun_shadows"},
        {.key = "lamps", .group = "Performance", .title = "Lamp shadows", .hint = "Of street lamps and headlights. Near keeps those around you.",
         .values = {{"off", "Off"}, {"near", "Near"}, {"all", "All"}}, .usual = "all", .live = true, .word = "lamps"},
        {.key = "far_models", .group = "Performance", .title = "Far models", .hint = "How simple things are while they are far away. Least is new: houses and cars change shape close to you, for the fewest milliseconds.",
         .values = {{"least", "Least"}, {"simplest", "Simplest"}, {"simple", "Simple"}, {"all", "Full"}}, .usual = "simple", .live = true, .word = "far_models"},
        {.key = "detail", .group = "Performance", .title = "Detail distance", .hint = "How close you have to come before the small things of a place appear.",
         .values = {{"0.25", "Very near"}, {"0.4", "Near"}, {"0.7", "Medium"}, {"title", "Full"}}, .usual = "0.4", .live = true, .word = "object_detail_distance"},
        {.key = "rays", .group = "Performance", .title = "Ray tracing data",
         .hint = "The game collects it in every frame, though this app draws without it. Off saves that work; light in the shade may look different.",
         .values = {{"on", "On"}, {"off", "Off"}}, .usual = "on", .live = true, .word = "rays"},

        {.key = "cuts", .group = "Performance", .title = "Extra cuts",
         .hint = "Small shadows at contacts, the scene's reflections in water, lens flares and the finest textures at their least. Saves the graphics chip a little more.",
         .values = {{"off", "Off"}, {"on", "On"}}, .usual = "off", .live = true, .word = "cuts"},
        {.key = "indirect", .group = "Performance", .title = "Indirect light",
         .hint = "Light that comes back from walls and the ground. Off saves its passes; places in the shade may look flatter and darker.",
         .values = {{"on", "On"}, {"off", "Off"}}, .usual = "on", .live = true, .word = "indirect_light"},

        {.key = "upscaler", .group = "Display", .title = "Upscaling",
         .hint = "Makes the picture as large as the screen. MetalFX is the sharpest, Light uses one frame, Simple costs the least.",
         .values = {{"metalfx-temporal", "MetalFX"}, {"metalfx-spatial", "Light"}, {"bilinear", "Simple"}}, .usual = "metalfx-temporal"},
        {.key = "between", .group = "Display", .title = "Frame generation",
         .hint = "Shows a made picture between two of the game's: smoother to look at, but the game itself is not faster and buttons answer a little later. "
                 "MetalFX makes it with Apple's AI and needs iOS 26. Needs Upscaling on MetalFX.",
         .values = {{"off", "Off"}, {"metalfx", "MetalFX (AI)"}, {"light", "Light"}}, .usual = "off", .live = true},
        {.key = "between_floor", .group = "Display", .title = "Frame generation when slow",
         .hint = "Under this rate of the game's own pictures no pictures are made between them (they answer late and their guesses show), "
                 "nor while the phone is critically hot.",
         .values = {{"0", "Stays on"}, {"20", "Off under 20 FPS"}, {"30", "Off under 30 FPS"}}, .usual = "0", .live = true,
         .variable = "GTA6RT_METAL_BETWEEN_FLOOR"},
        {.key = "hud", .group = "Display", .title = "Performance panel", .hint = "Over the game: the frames alone, or with times, load, memory and shaders.",
         .values = {{"off", "Hidden"}, {"fps", "FPS"}, {"full", "Full"}}, .usual = "fps", .live = true},
        {.key = "hud_side", .group = "Display", .title = "Panel on the", .hint = "Side of the screen.",
         .values = {{"left", "Left"}, {"right", "Right"}}, .usual = "left", .live = true},
        {.key = "metal_hud", .group = "Display", .title = "Metal HUD",
         .hint = "Apple's own numbers over the game: frames, GPU time, memory. After switching it on, close the app and open it again if it does not show.", .kind = Kind::Switch, .usual = "off", .live = true},
        {.key = "awake", .group = "Display", .title = "Keep the screen on", .hint = "While the game is open.", .kind = Kind::Switch, .usual = "on"},

        {.key = "graphics", .group = "Graphics", .title = "Game graphics",
         .hint = "Lightest is the fastest, Light cuts what costs most, Own is the game's. The rows below change single things of it.",
         .values = {{"lightest", "Lightest"}, {"light", "Light"}, {"game", "Own"}}, .usual = "lightest", .live = true},
        levels("reflection_quality", "Reflections", "In glass, metal and wet streets."),
        levels("global_illumination_quality", "Indirect light", "Light that comes back from walls and the ground.", false),
        levels("directional_shadow_quality", "Shadow sharpness", "Of the sun and the moon."),
        levels("local_shadow_quality", "Lamp shadow sharpness", "Of street lamps and headlights."),
        levels("shadow_soft_shadows", "Soft shadows", "Edges that blur with the distance."),
        levels("shadow_grass_shadows", "Grass shadows", "Under grass and plants."),
        levels("volumetrics_quality", "Fog and light beams", "Haze, clouds near the ground, beams of light."),
        levels("water_quality", "Water", "Its surface."),
        levels("water_simulation_quality", "Waves", "How finely the water moves."),
        levels("particle_quality", "Particles", "Smoke, sparks, spray."),
        quality("grass_lod", "Grass distance", "How far grass is drawn.", {{"0.25", "Near"}, {"0.5", "Medium"}, {"1", "Far"}}),
        levels("tree_quality", "Trees", "Leaves and branches."),
        levels("tessellation", "Relief", "Real depth in the ground and in walls."),
        levels("subsurface_scatter_quality", "Skin", "Light that goes into skin."),
        levels("hair_simulation_quality", "Hair", "How it moves."),
        levels("mirror_quality", "Mirrors", "Of cars and rooms."),
        levels("decal_quality", "Marks", "Dirt, posters, tyre marks."),
        levels("people_texture_limit", "People's textures", "Clothes and faces from near."),
        levels("vehicle_texture_limit", "Car textures", "Paint and interiors from near."),
        quality("vehicle_hd_count", "Detailed cars", "How many at once have their finest model.", {{"0", "None"}, {"1", "1"}, {"3", "3"}, {"6", "6"}}),
        on_off("motion_blur", "Motion blur", "Smears what moves fast."),

        {.key = "sound", .group = "Advanced", .title = "Sound", .hint = "Off also saves the work of decoding it.", .kind = Kind::Switch, .usual = "on"},
        {.key = "vibration", .group = "Controls", .title = "Controller vibration", .hint = "Of a connected controller.", .kind = Kind::Switch, .usual = "on"},
        {.key = "name", .group = "Advanced", .title = "Player name", .hint = "Up to 15 plain letters, digits and signs.", .kind = Kind::Text, .usual = "Player"},
        {.key = "unready", .group = "Advanced", .title = "Shaders not ready yet",
         .hint = "Leave out: the picture goes on, and what needs them appears a little later. Wait: it stands still until they are made.",
         .values = {{"compute", "Leave out"}, {"all", "Wait"}}, .usual = "compute"},
        {.key = "recover", .group = "Advanced", .title = "Change settings after a bad end",
         .hint = "When a game ends by an error, the next one starts with settings that go against its cause. Yours stay as they are.", .kind = Kind::Switch, .usual = "on"},
        variable("GTA6RT_TITLE_STREAM_MIB", "Streaming memory", "For the city around you. Less leaves iOS more room; with more, less pops up late.",
                 {{"1792", "1.75 GiB"}, {"2560", "2.5 GiB"}, {"3072", "3 GiB"}}),
        variable("GTA6RT_METAL_COMPILE_THREADS", "Shader threads", "How many shaders are compiled at once. More shorten the first freezes and take time from the game.",
                 {{"1", "1"}, {"2", "2"}, {"4", "4"}}),
        variable("GTA6RT_METAL_PCACHE", "Learn from earlier runs", "Compiles at the start what earlier runs used.", {{"0", "Off"}}),
        variable("GTA6RT_METAL_START_AT_RECORD", "Early compiling", "Starts on a shader as soon as the game names it.", {{"0", "Off"}}),
        variable("GTA6RT_METAL_RAYTRACING", "Ray tracing", "Heavy, and not finished.", {{"1", "On"}}),
        variable("LEONIDA_FRAME_PACING", "Frame pacing", "Off lets the game run ahead of the display.", {{"0", "Off"}}),
        variable("GTA6RT_METAL_SUBMIT_AHEAD", "Drawing in groups", "What the game draws close together is made ready in one go. Off is slower.", {{"0", "Off"}}),
        variable("LEONIDA_SHORTCUTS", "Shortcuts", "What is known from the last time is not worked out again. Off is slower; try it when something is drawn wrong.", {{"0", "Off"}}),
        variable("GTA6RT_METAL_STAGE_ORDER", "Work side by side", "Shapes of one step are worked out while the last one is still being coloured. Off is slower; try it when things flicker.", {{"0", "Off"}}),
        variable("GTA6RT_METAL_PRESENT_ORDER", "Frames in order", "Off may show an older frame for a newer one.", {{"0", "Off"}}),
        variable("GTA6RT_TITLE_FIXES", "Repairs of the game", "Corrects faults of the game that stop it here, and holds the settings above.", {{"off", "Off"}}),
        variable("GTA6RT_FEX_TSO", "Processor memory order", "Off is faster and can crash. Full is slower and the safest.", {{"0", "Off"}, {"full", "Full"}}),
        variable("PORTBETA_TITLE_WATCHDOG", "The game's own watchdog", "On, the game ends itself when it stands still for 30 seconds.", {{"on", "On"}}),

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

const std::vector<Preset>& presets() {
    static const std::vector<Preset> all = {
        {"Recommended", "An even picture of 480p that MetalFX enlarges, quiet streets, the shadows of the sun and of the lamps.", {}},
        {"Fastest", "As many frames as the phone can make: 360p, no limit, no shadows, no indirect light, the simplest models, details only from very near.",
         {{"fps", "max"}, {"size", "360p"}, {"sun_shadows", "off"}, {"lamps", "off"}, {"far_models", "least"}, {"detail", "0.25"}, {"rays", "off"}, {"cuts", "on"},
          {"indirect", "off"}}},
        {"Coolest", "The least work for the processor and the least heat: 20 frames a second and no more, 360p, no shadows, no indirect light, the simplest models.",
         {{"fps", "20"}, {"rest", "1"}, {"size", "360p"}, {"sun_shadows", "off"}, {"lamps", "off"}, {"far_models", "least"}, {"detail", "0.25"}, {"rays", "off"}, {"cuts", "on"},
          {"indirect", "off"}}},
        {"Balanced", "A 540p picture that MetalFX enlarges, a few more people and cars, far models as the game has them.",
         {{"size", "540p"}, {"people", "few"}, {"cars", "few"}, {"far_models", "all"}}},
        {"Best quality", "The game as it was made: full streets, all shadows, its own graphics. Far fewer frames.",
         {{"size", "720p"}, {"enlarged", "1080"}, {"menus", "2160"}, {"textures", "0"}, {"people", "all"}, {"cars", "all"}, {"far_models", "all"}, {"detail", "title"}, {"graphics", "game"}, {"lighter", "off"}}},
    };
    return all;
}

std::vector<std::pair<std::string, std::string>> all_values(const Preset& p) {
    static constexpr std::string_view kPicture[] = {"fps", "rest", "graphics", "upscaler", "enlarged", "menus", "textures"};  // besides the words
    std::vector<std::pair<std::string, std::string>> out;
    for (const Option& o : options()) {
        if (o.word.empty() && std::find(std::begin(kPicture), std::end(kPicture), o.key) == std::end(kPicture)) continue;
        const auto it = std::find_if(p.values.begin(), p.values.end(), [&](const auto& v) { return v.first == o.key; });
        out.emplace_back(o.key, it == p.values.end() ? o.usual : it->second);
    }
    return out;
}

const Preset* preset_in_use(const ValueOf& value_of) {
    for (const Preset& p : presets()) {
        const auto values = all_values(p);
        if (std::all_of(values.begin(), values.end(), [&](const auto& v) { return checked_value(option(v.first), value_of(v.first)) == v.second; })) return &p;
    }
    return nullptr;
}

std::string in_force(const std::string& key, const ValueOf& value_of) {
    const std::string own = checked_value(option(key), value_of(key));
    if (checked_value(option("boost"), value_of("boost")) == "on" && key != "upscaler")
        for (const auto& [name, value] : all_values(presets()[1]))
            if (name == key) return key == "size" ? std::min(own, value) : value;  // never larger than chosen; three digits each
    return own;
}

std::string title_graphics(const ValueOf& value_of) {
    std::string out = in_force("graphics", value_of);
    for (const Option& o : options()) {
        if (o.word.empty()) continue;
        if (const std::string value = in_force(o.key, value_of); !value.empty()) out += ";" + o.word + "=" + value;
    }
    return out;
}

int between_way(const std::string& value) { return value == "metalfx" ? 1 : value == "light" ? 2 : 0; }

std::vector<std::pair<std::string, std::string>> engine_environment(const ValueOf& value_of) {
    const auto value = [&](const char* key) { return in_force(key, value_of); };
    const std::string fps = value("fps");
    std::vector<std::pair<std::string, std::string>> out = {
        {"LEONIDA_PRESENT_UNCAP", fps == "max" ? "1" : "0"},
        {"PORTBETA_TARGET_FPS", fps == "max" ? "" : fps},
        {"GTA6RT_TITLE_GRAPHICS", title_graphics(value_of)},
        {"GTA6RT_UPSCALER", value("upscaler")},
        {"GTA6RT_METAL_BETWEEN", std::to_string(between_way(value("between")))},
        {"PORTBETA_HUD", "off"},  // the engine's own; the app shows the numbers (UI/PerformancePanel.mm)
        {"GTA6RT_METAL_SHADER_WAIT", value("unready")},
        {"GTA6RT_METAL_DRAW_WAIT", value("unready") == "all" ? "1" : "once"},
        {"GTA6RT_AUDIO", value("sound")},
        {"GTA6RT_RUMBLE", value("vibration") == "on" ? "1" : "0"},
        {"LEONIDA_GAMERTAG", value("name")},
        {"PORTBETA_TITLE_ARGS", value("arguments")},
        {"GTA6RT_LOG_LEVEL", value("log")},
    };
    for (const Option& o : options())
        if (!o.variable.empty()) out.emplace_back(o.variable, value(o.key.c_str()));
    return out;
}

}  // namespace via::app
