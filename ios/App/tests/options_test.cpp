// Host test of Options.cpp: every option is one the engine can take, and a run starts with exactly what the rows say.
#include "../../../host/src/title_graphics.h"
#include "../Options.h"

#include <cstdio>
#include <map>
#include <set>
#include <string>

using namespace via::app;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static std::map<std::string, std::string> environment(const std::map<std::string, std::string>& chosen) {
    std::map<std::string, std::string> out;
    for (const auto& [name, value] : engine_environment([&](const std::string& key) {
             const auto it = chosen.find(key);
             return it == chosen.end() ? option(key).usual : it->second;
         }))
        CHECK(out.emplace(name, value).second);
    return out;
}

int main() {
    std::set<std::string> keys;
    for (const Option& o : options()) {
        CHECK(keys.insert(o.key).second);
        CHECK(!o.title.empty() && !o.group.empty() && !o.hint.empty());
        CHECK(checked_value(o, o.usual) == o.usual);
        CHECK((o.kind == Option::Kind::Choice) == (o.values.size() >= 2));
        CHECK(o.usual.empty() || o.kind == Option::Kind::Text || o.word.empty() || !o.values.empty());
        CHECK(checked_value(o, "\x01") == o.usual);
    }

    const auto fresh = environment({});
    CHECK(fresh.at("LEONIDA_PRESENT_UNCAP") == "0" && fresh.at("PORTBETA_TARGET_FPS") == "steady");
    CHECK(fresh.at("PORTBETA_HUD") == "off" && fresh.at("GTA6RT_AUDIO") == "on" && fresh.at("GTA6RT_RUMBLE") == "1");
    CHECK(fresh.at("GTA6RT_UPSCALER") == "metalfx-temporal" && fresh.at("LEONIDA_GAMERTAG") == "Player");
    CHECK(fresh.at("GTA6RT_TITLE_GRAPHICS") == "lightest;lighter=on;size=480p;people=fewest;cars=fewest;sun_shadows=all;lamps=all;far_models=simple;object_detail_distance=0.4;rays=on;cuts=off;indirect_light=on");
    CHECK(fresh.at("GTA6RT_TITLE_LINES") == "720" && fresh.at("GTA6RT_TITLE_MENU_LINES") == "1080");
    CHECK(environment({{"enlarged", "1080"}, {"menus", "2160"}}).at("GTA6RT_TITLE_LINES") == "1080");
    CHECK(fresh.at("GTA6RT_METAL_TEXTURE_TRIM") == "2" && environment({{"textures", "0"}}).at("GTA6RT_METAL_TEXTURE_TRIM") == "0");
    CHECK(environment({{"graphics", "game"}, {"motion_blur", "off"}}).at("GTA6RT_TITLE_GRAPHICS").rfind("game;", 0) == 0);
    CHECK(environment({{"motion_blur", "off"}}).at("GTA6RT_TITLE_GRAPHICS").ends_with(";motion_blur=off"));
    CHECK(fresh.at("GTA6RT_TITLE_STREAM_MIB").empty() && environment({{"GTA6RT_TITLE_STREAM_MIB", "3072"}}).at("GTA6RT_TITLE_STREAM_MIB") == "3072");
    CHECK(fresh.at("PORTBETA_TITLE_ARGS").empty() && fresh.at("GTA6RT_LOG_LEVEL") == "info" && fresh.at("GTA6RT_METAL_SHADER_WAIT") == "compute" && fresh.at("GTA6RT_METAL_DRAW_WAIT") == "once");

    const auto chosen = environment({{"fps", "30"}, {"sound", "off"}, {"vibration", "off"}, {"name", "Ali 1"}, {"hud", "off"}, {"arguments", "-one -two"}, {"unready", "all"}});
    CHECK(chosen.at("LEONIDA_PRESENT_UNCAP") == "0" && chosen.at("PORTBETA_TARGET_FPS") == "30");
    CHECK(environment({{"fps", "20"}}).at("PORTBETA_TARGET_FPS") == "20" && environment({{"fps", "20"}}).at("LEONIDA_PRESENT_UNCAP") == "0");
    CHECK(fresh.at("GTA6RT_METAL_PASS_REST") == "0" && environment({{"rest", "1"}}).at("GTA6RT_METAL_PASS_REST") == "1");
    CHECK(environment({{"fps", "max"}}).at("LEONIDA_PRESENT_UNCAP") == "1" && environment({{"fps", "max"}}).at("PORTBETA_TARGET_FPS").empty());
    CHECK(chosen.at("GTA6RT_AUDIO") == "off" && chosen.at("GTA6RT_RUMBLE") == "0");
    CHECK(chosen.at("LEONIDA_GAMERTAG") == "Ali 1" && chosen.at("PORTBETA_TITLE_ARGS") == "-one -two" && chosen.at("GTA6RT_METAL_SHADER_WAIT") == "all" && chosen.at("GTA6RT_METAL_DRAW_WAIT") == "1");

    // What an older version of the app stored, or a name the game cannot take, does not reach the engine.
    const auto odd = environment({{"fps", "60"}, {"upscaler", "fsr4"}, {"name", "sixteen letters!"}, {"sound", ""}});
    CHECK(odd.at("PORTBETA_TARGET_FPS") == "steady" && odd.at("GTA6RT_UPSCALER") == "metalfx-temporal" && odd.at("LEONIDA_GAMERTAG") == "Player");
    CHECK(odd.at("GTA6RT_AUDIO") == "on");
    CHECK(checked_value(option("name"), "\xd8\xb9\xd9\x84\xd9\x8a") == "Player" && checked_value(option("name"), "") == "Player");
    CHECK(checked_value(option("name"), "fifteen letters") == "fifteen letters");

    // The engine takes every value of the title's settings that a row offers.
    for (const Option& o : options())
        for (const Option::Value& v : o.values)
            if (!o.word.empty() || o.key == "graphics") {
                host::title::Graphics g;
                CHECK(g.choose(environment({{o.key, v.value}}).at("GTA6RT_TITLE_GRAPHICS")).empty());
            }

    const auto in_use = [](std::map<std::string, std::string> chosen) {
        const Preset* p = preset_in_use([&](const std::string& key) { return chosen.count(key) ? chosen[key] : option(key).usual; });
        return p ? p->name : "";
    };
    CHECK(in_use({}) == "Recommended" && in_use({{"people", "all"}}).empty() && in_use({{"hud", "off"}}) == "Recommended");
    for (const Preset& p : presets()) {
        const auto values = all_values(p);
        CHECK(in_use({values.begin(), values.end()}) == p.name);
        for (const auto& [key, value] : values) CHECK(checked_value(option(key), value) == value);
        for (const auto& [key, value] : p.values) CHECK(value != option(key).usual);
    }

    // The boost stands over the person's own choices and gives them back.
    const std::map<std::string, std::string> own = {{"fps", "30"}, {"people", "all"}, {"enlarged", "1080"}, {"textures", "0"}, {"upscaler", "bilinear"}, {"reflection_quality", "high"}};
    auto boosted = own;
    boosted["boost"] = "on";
    const auto fast = environment(boosted), slow = environment(own);
    CHECK(fast.at("LEONIDA_PRESENT_UNCAP") == "1" && fast.at("PORTBETA_TARGET_FPS").empty() && fast.at("GTA6RT_UPSCALER") == "bilinear");
    CHECK(fast.at("GTA6RT_TITLE_GRAPHICS") == "lightest;lighter=on;size=360p;people=fewest;cars=fewest;sun_shadows=off;lamps=off;far_models=least;object_detail_distance=0.25;rays=off;cuts=on;indirect_light=off");
    for (const auto& [own_size, size] : {std::pair("720p", "size=360p;"), std::pair("270p", "size=270p;"), std::pair("240p", "size=240p;")})  // no boost draws more than chosen
        CHECK(environment({{"boost", "on"}, {"size", own_size}}).at("GTA6RT_TITLE_GRAPHICS").find(size) != std::string::npos);
    CHECK(fast.at("GTA6RT_TITLE_LINES") == "720" && slow.at("GTA6RT_TITLE_LINES") == "1080");
    CHECK(fast.at("GTA6RT_METAL_TEXTURE_TRIM") == "2" && slow.at("GTA6RT_METAL_TEXTURE_TRIM") == "0");
    CHECK(environment({{"rest", "1"}, {"boost", "on"}}).at("GTA6RT_METAL_PASS_REST") == "0");  // the fewest milliseconds, not the coolest
    CHECK(slow.at("PORTBETA_TARGET_FPS") == "30" && slow.at("GTA6RT_TITLE_GRAPHICS").find("people=all") != std::string::npos);

    CHECK(label_of(option("fps"), "max") == "Max" && label_of(option("sound"), "off") == "Off" && label_of(option("name"), "Ali") == "Ali");
    std::printf("options_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
