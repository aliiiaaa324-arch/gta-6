// The places and ranges: Mandy/Leonida, crates/leonida-game/src/settings.rs (GPL-3.0-or-later). The distances, sample counts and
// reflection sizes of "lightest" and "light" follow Leila's presets (tshado, GPL-3.0), the numbers of the title's data in "lightest" and in
// the words those BareMetalVI-iOS (GPL-3.0) uses on an iPhone 17 Pro Max.
#include "title_graphics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace host::title {

namespace {

enum class Kind { Level, Number, Real, Switch };  // Level: 0 low to 3 ultra; Switch: one byte

struct Setting {
    const char* key;
    std::uint32_t at;
    Kind kind;
    double least, most;
};

// Left out: what no code of the title reads, the output size (its interface memory is made for one size) and rt_local_shadows (the title
// ends when it changes after the start).
constexpr Setting kSettings[] = {
    {"directional_shadow_quality", 0x4A0, Kind::Level, 0, 3},
    {"global_illumination_quality", 0x4A8, Kind::Level, 0, 2},  // ultra: white fog
    {"lighting_quality", 0x4B4, Kind::Level, 0, 3},
    {"local_shadow_quality", 0x4B8, Kind::Level, 0, 3},
    {"mirror_quality", 0x4BC, Kind::Level, 0, 3},
    {"particle_quality", 0x4C0, Kind::Level, 0, 3},
    {"reflection_quality", 0x4C4, Kind::Level, 0, 3},
    {"subsurface_scatter_quality", 0x4C8, Kind::Level, 0, 3},
    {"tessellation", 0x4D0, Kind::Level, 0, 3},
    {"volumetrics_quality", 0x4D8, Kind::Level, 0, 3},
    {"water_quality", 0x4DC, Kind::Level, 0, 3},
    {"async_compute_enabled", 0x4F0, Kind::Switch, 0, 1},
    {"alpha_transmission", 0x4F4, Kind::Level, 0, 3},
    {"bvh_quality", 0x4F8, Kind::Level, 0, 3},
    {"damage_models_enabled", 0x4FC, Kind::Switch, 0, 1},
    {"decal_quality", 0x500, Kind::Level, 0, 3},
    {"decoration_texture_shift", 0x504, Kind::Number, 0, 3},
    {"deepsurface_quality", 0x508, Kind::Level, 0, 3},
    {"directional_screen_space_shadow_quality", 0x50C, Kind::Real, 0, 2},  // above 2 the picture breaks
    {"fur_display_quality", 0x514, Kind::Level, 0, 3},
    {"grass_lod", 0x518, Kind::Real, 0.25, 4},
    {"hair_gpu_memory_budget", 0x51C, Kind::Level, 0, 3},
    {"hair_simulation_quality", 0x520, Kind::Level, 0, 3},
    {"object_detail_distance", 0x524, Kind::Real, 0.25, 4},
    {"texture_distance_all", 0x528, Kind::Real, 0.25, 4},
    {"small_cull_threshold", 0x55C, Kind::Real, 0, 4},
    {"texture_upgrades_a_frame", 0x560, Kind::Number, 1, 40},
    {"texture_streaming_quality", 0x564, Kind::Level, 0, 3},
    {"lens_flares_screen_res_div_exponent", 0x568, Kind::Number, 0, 4},
    {"motion_blur", 0x56C, Kind::Switch, 0, 1},
    {"people_texture_limit", 0x57C, Kind::Level, 0, 3},
    {"people_props_texture_limit", 0x580, Kind::Level, 0, 3},
    {"pom_quality", 0x584, Kind::Level, 0, 3},
    {"rt_directional_shadows", 0x588, Kind::Level, 0, 3},
    {"rt_lod_light_shadows", 0x590, Kind::Switch, 0, 1},
    {"rt_dynamic_shadows", 0x591, Kind::Switch, 0, 1},
    {"scaling_mode", 0x594, Kind::Number, 0, 4},
    {"shadow_alpha_shadow_quality", 0x59C, Kind::Level, 0, 3},
    {"shadow_alpha_tinted_shadows", 0x5A0, Kind::Switch, 0, 1},
    {"shadow_grass_shadows", 0x5A4, Kind::Level, 0, 3},
    {"shadow_long_shadows", 0x5A8, Kind::Switch, 0, 1},
    {"shadow_particle_shadows", 0x5A9, Kind::Switch, 0, 1},
    {"shadow_soft_shadows", 0x5AC, Kind::Level, 0, 3},
    {"ssro_sample_count", 0x5B8, Kind::Number, 1, 8},
    {"tree_quality", 0x5C8, Kind::Level, 0, 3},
    {"tree_tessellation_enabled", 0x5CC, Kind::Switch, 0, 1},
    {"imposter_quality", 0x5D0, Kind::Level, 0, 3},
    {"vehicle_lod_bias", 0x5D4, Kind::Real, -1, 1},
    {"vehicle_texture_limit", 0x5D8, Kind::Level, 0, 3},
    {"vehicle_hd_count", 0x5DC, Kind::Number, 0, 8},
    {"volumetrics_lighting_quality", 0x5E0, Kind::Level, 0, 3},
    {"volumetrics_raymarch_resolution_unclamped", 0x5E8, Kind::Switch, 0, 1},
    {"water_lighting_quality", 0x5EC, Kind::Level, 0, 3},
    {"water_reflection_res_x", 0x5F0, Kind::Number, 128, 2048},
    {"water_reflection_res_y", 0x5F4, Kind::Number, 64, 1024},
    {"water_reflection_ssr", 0x5F8, Kind::Switch, 0, 1},
    {"water_simulation_quality", 0x604, Kind::Level, 0, 3},
    {"water_surface_wave_sim_quality", 0x608, Kind::Level, 0, 3},
    {"water_tessellation_quality", 0x60C, Kind::Level, 0, 3},
    {"weapon_texture_limit", 0x610, Kind::Level, 0, 3},
    {"world_height_shadow_quality", 0x614, Kind::Real, 0, 3},
    {"map_msaa", 0x618, Kind::Switch, 0, 1},
    {"vrs_enabled", 0x619, Kind::Switch, 0, 1},
    {"timecycle_quality", 0x61C, Kind::Level, 0, 3},
    {"texture_level_bias", 0x620, Kind::Real, -2, 1},
};

// The costly parts of a world frame at their low level (global illumination, reflections, volumetrics, shadows, water), shorter distances.
constexpr const char* kLight =
    "render_scale=0.58;object_detail_distance=0.5;grass_lod=0.25;small_cull_threshold=2;decoration_texture_shift=2;ssro_sample_count=1;"
    "water_reflection_res_x=256;water_reflection_res_y=128;motion_blur=off;"
    "global_illumination_quality=low;reflection_quality=low;mirror_quality=low;volumetrics_quality=low;volumetrics_lighting_quality=low;"
    "volumetrics_raymarch_resolution_unclamped=off;directional_shadow_quality=low;local_shadow_quality=low;shadow_alpha_shadow_quality=low;"
    "shadow_grass_shadows=low;shadow_soft_shadows=low;shadow_long_shadows=off;water_quality=low;water_lighting_quality=low;"
    "water_simulation_quality=low;water_surface_wave_sim_quality=low;water_tessellation_quality=low";
// And everything else that has a low level.
constexpr const char* kLightest =
    "render_scale=0.5;object_detail_distance=0.3;small_cull_threshold=3;decoration_texture_shift=3;texture_level_bias=0.5;"
    "water_reflection_res_x=128;water_reflection_res_y=64;vehicle_hd_count=1;damage_models_enabled=off;shadow_alpha_tinted_shadows=off;"
    "shadow_particle_shadows=off;rt_directional_shadows=low;rt_dynamic_shadows=off;rt_lod_light_shadows=off;tree_tessellation_enabled=off;"
    "lighting_quality=low;particle_quality=low;subsurface_scatter_quality=low;tessellation=low;alpha_transmission=low;bvh_quality=low;"
    "decal_quality=low;deepsurface_quality=low;fur_display_quality=low;hair_simulation_quality=low;pom_quality=low;tree_quality=low;"
    "imposter_quality=low;people_texture_limit=low;people_props_texture_limit=low;vehicle_texture_limit=low;weapon_texture_limit=low;"
    "lamp_views=1;lamp_distance=0;decal_dist=0.3;far_faces=5;people_lod=0.5;vehicle_lod=0.5;queue_mask=0;sun_half=1";

// The choices of the app's menu, a word for a group of values.
struct Word {
    std::string_view word;
    const char* stands_for;
};
constexpr Word kWords[] = {
    {"size=240p", "render_lines=240"},
    {"size=270p", "render_lines=270"},
    {"size=360p", "render_lines=360"},
    {"size=480p", "render_lines=480"},
    {"size=540p", "render_lines=540"},
    {"size=720p", "render_lines=720"},
    {"people=fewest", "people=0;people2=0;scenario_people=0.25;scenario2=0.25"},
    {"people=few", "people=0.25;people2=0.25;scenario_people=0.5;scenario2=0.5"},
    {"people=half", "people=0.5;people2=0.5;scenario_people=0.5;scenario2=0.5"},
    {"people=all", "people=title;people2=title;scenario_people=title;scenario2=title"},
    {"cars=fewest", "traffic=0;parked=0.25"},
    {"cars=few", "traffic=0.25;parked=0.5"},
    {"cars=half", "traffic=0.5;parked=0.5"},
    {"cars=all", "traffic=title;parked=title"},
    {"rays=on", "rt_off=title"},
    {"rays=off", "rt_off=1"},
    {"indirect_light=on", "indirect=title"},
    {"indirect_light=off", "indirect=0"},
    {"sun_shadows=off", "sun_min=1e9"},
    {"sun_shadows=near", "sun_min=title;cascades=0xF1;cascade_dist=0.5;sun_half=1"},
    {"sun_shadows=all", "sun_min=title;cascades=title;cascade_dist=title"},
    {"lamps=off", "lamp_views=1;lamp_distance=0"},
    {"lamps=near", "lamp_views=3;lamp_distance=0.6"},
    {"lamps=all", "lamp_views=title;lamp_distance=title"},
    // Less than BareMetalVI-iOS ran with. Not seen on a phone yet.
    {"far_models=least",
     "lod0=0.45;lod1=0.45;lod2=0.45;lod3=0.45;lod4=0.45;lod5=0.45;lod6=0.45;people_lod=0.4;vehicle_lod=0.4;object_detail_distance=0.25"},
    {"far_models=simplest", "lod0=0.6;lod1=0.6;lod2=0.6;lod3=0.6;lod4=0.6;lod5=0.6;lod6=0.6;object_detail_distance=0.25"},
    {"far_models=simple", "lod0=title;lod1=title;lod2=title;lod3=title;lod4=title;lod5=title;lod6=title;object_detail_distance=0.4"},
    {"far_models=all",
     "lod0=title;lod1=title;lod2=title;lod3=title;lod4=title;lod5=title;lod6=title;people_lod=title;vehicle_lod=title;object_detail_distance=title"},
    // What "lightest" leaves as it is, at the least the title's own settings know. Not seen on a phone yet.
    {"cuts=off", ""},
    {"cuts=on",
     "directional_screen_space_shadow_quality=0;water_reflection_ssr=off;lens_flares_screen_res_div_exponent=4;world_height_shadow_quality=0;"
     "hair_gpu_memory_budget=low;timecycle_quality=low;volumetrics_raymarch_resolution_unclamped=off;texture_level_bias=1"},
};

// Each step whole. BareMetalVI-iOS measured 5.17 to 7.61 pictures a second on an iPhone 17 Pro Max with the far models at about the second
// one's distances, and a quarter less energy a frame with the sun's nearest cascade alone.
constexpr const char* kLighter[Graphics::kSteps] = {
    "lod0=0.8;lod1=0.8;lod2=0.8;lod3=0.8;lod4=0.8;lod5=0.8;lod6=0.8;people_lod=0.7;vehicle_lod=0.7;object_detail_distance=0.35",
    "lod0=0.6;lod1=0.6;lod2=0.6;lod3=0.6;lod4=0.6;lod5=0.6;lod6=0.6;people_lod=0.5;vehicle_lod=0.5;object_detail_distance=0.25;decal_dist=0.3;"
    "cascade_limit=2",
    "lod0=0.5;lod1=0.5;lod2=0.5;lod3=0.5;lod4=0.5;lod5=0.5;lod6=0.5;people_lod=0.5;vehicle_lod=0.5;object_detail_distance=0.25;decal_dist=0.3;"
    "cascade_limit=2;cascades=0xF1;cascade_dist=0.5;lamp_views=3;lamp_distance=0.6",
};

const Setting* setting(std::string_view key) {
    for (const Setting& s : kSettings)
        if (key == s.key) return &s;
    return nullptr;
}

std::uint32_t word_of(const Setting& s, double value) {
    if (s.kind != Kind::Real) return static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lround(value)));
    const float f = static_cast<float>(value);
    std::uint32_t w;
    std::memcpy(&w, &f, 4);
    return w;
}

double value_of(const Setting& s, std::uint32_t word) {
    if (s.kind != Kind::Real) return static_cast<std::int32_t>(word);
    float f;
    std::memcpy(&f, &word, 4);
    return f;
}

std::uint32_t read(const Setting& s, const std::uint8_t* block) {
    std::uint32_t w = block[s.at];
    if (s.kind != Kind::Switch) std::memcpy(&w, block + s.at, 4);
    return w;
}

void write(const Setting& s, std::uint8_t* block, std::uint32_t word) {
    if (s.kind == Kind::Switch) block[s.at] = static_cast<std::uint8_t>(word);
    else std::memcpy(block + s.at, &word, 4);
}

std::optional<double> number(std::string_view text) {
    constexpr std::pair<std::string_view, double> kNames[] = {{"low", 0}, {"medium", 1}, {"high", 2}, {"ultra", 3}, {"off", 0}, {"on", 1}};
    for (const auto& [name, value] : kNames)
        if (text == name) return value;
    const std::string s(text);
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || *end || !std::isfinite(v)) return std::nullopt;
    return v;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && std::strchr(" \t\r\n", s.front())) s.remove_prefix(1);
    while (!s.empty() && std::strchr(" \t\r\n", s.back())) s.remove_suffix(1);
    return s;
}

template <class F>
void each(std::string_view text, const char* separators, const F& take) {
    while (!text.empty()) {
        const std::size_t end = std::min(text.find_first_of(separators), text.size());
        if (const std::string_view part = trimmed(text.substr(0, end)); !part.empty()) take(part);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
}

}  // namespace

std::string Graphics::choose(std::string_view text) {
    for (auto& [key, w] : words_) w.chosen.reset();
    scale_ = 0;
    lighter_ = false;
    held_.clear();
    std::string refused;
    const auto take = [&](std::string_view part, const auto& again) -> void {
        if (part == "game") return;
        for (const Word& w : kWords)
            if (part == w.word) return each(w.stands_for, ";", [&](std::string_view p) { again(p, again); });
        if (part == "light" || part == "lightest") {
            each(kLight, ";", [&](std::string_view p) { again(p, again); });
            if (part == "lightest") each(kLightest, ";", [&](std::string_view p) { again(p, again); });
            return;
        }
        const std::size_t eq = part.find('=');
        const std::string_view key = trimmed(part.substr(0, eq));
        const std::string_view text = eq == part.npos ? part.substr(part.size()) : trimmed(part.substr(eq + 1));
        const std::optional<double> value = number(text);
        const Setting* s = setting(key);
        const Value* v = value_named(key);
        const std::optional<std::uint32_t> bits = v && value ? bits_of(*v, *value) : std::nullopt;
        if (v && (bits || text == "title")) {
            std::erase_if(held_, [&](const Held& h) { return h.value == v; });
            if (bits) held_.push_back({v, *bits});
        } else if (key == "lighter" && value && (*value == 0 || *value == 1)) lighter_ = *value != 0;
        else if (key == "render_scale" && text == "title") scale_ = 0;
        else if (value && key == "render_scale" && *value >= 0.25 && *value <= 1) scale_ = *value;
        else if (value && key == "render_lines" && *value >= 240 && *value <= 1080) scale_ = *value;
        else if (s && text == "title") {
            if (const auto it = words_.find(std::string_view(s->key)); it != words_.end()) it->second.chosen.reset();
        }
        else if (value && s && *value >= s->least && *value <= s->most) words_[s->key].chosen = word_of(*s, *value);
        else refused.append(refused.empty() ? "" : "; ").append(part);
    };
    each(text, ";,\n", [&](std::string_view part) { take(part, take); });
    return refused;
}

void Graphics::put(std::uint8_t* block) {
    for (const Setting& s : kSettings) {
        const auto it = words_.find(std::string_view(s.key));
        if (it == words_.end()) continue;
        Words& w = it->second;
        const std::uint32_t was = read(s, block);
        const bool left_by_us = w.ours && was == *w.ours;
        if (!left_by_us) w.own = was;
        if (w.chosen) {
            write(s, block, *w.chosen);
            w.ours = w.chosen;
        } else if (left_by_us && w.own) {
            write(s, block, *w.own);
        }
    }
}

std::string Graphics::kept() const {
    std::string out;
    for (const auto& [key, w] : words_) {
        if (!w.own || !w.ours) continue;
        char line[96];
        std::snprintf(line, sizeof line, "%s %08x %08x\n", key.c_str(), *w.own, *w.ours);
        out += line;
    }
    return out;
}

void Graphics::recall(std::string_view kept) {
    each(kept, "\n", [&](std::string_view line) {
        char key[64];
        unsigned own = 0, ours = 0;
        if (std::sscanf(std::string(line).c_str(), "%63s %8x %8x", key, &own, &ours) != 3 || !setting(key)) return;
        words_[key].own = own;
        words_[key].ours = ours;
    });
}

std::string Graphics::summary() const {
    std::string out;
    char text[128];
    for (const Setting& s : kSettings) {
        const auto it = words_.find(std::string_view(s.key));
        if (it == words_.end() || !it->second.chosen) continue;
        const Words& w = it->second;
        std::snprintf(text, sizeof text, "%s%s %g", out.empty() ? "" : ", ", s.key, value_of(s, *w.chosen));
        out += text;
        if (w.own && *w.own != *w.chosen) {
            std::snprintf(text, sizeof text, " (the title's %g)", value_of(s, *w.own));
            out += text;
        }
    }
    if (scale_ > 0) {
        std::snprintf(text, sizeof text, "%s%s %g", out.empty() ? "" : ", ", scale_ > 1 ? "render_lines" : "render_scale", scale_);
        out += text;
    }
    return out.empty() ? "the title's own" : out;
}

namespace {
template <class F>
void each_lighter(int step, const F& take) {  // key, number
    each(kLighter[std::min(step, Graphics::kSteps) - 1], ";", [&](std::string_view part) {
        const std::size_t eq = part.find('=');
        take(part.substr(0, eq), *number(part.substr(eq + 1)));
    });
}
}  // namespace

std::optional<float> Graphics::detail_distance(int step) const {
    std::optional<float> out;
    if (const auto it = words_.find(std::string_view("object_detail_distance")); it != words_.end()) {
        const Words& w = it->second;
        float f = 0;
        if (const std::optional<std::uint32_t> word = w.chosen ? w.chosen : w.ours ? w.own : std::nullopt) std::memcpy(&f, &*word, 4);
        if (f > 0) out = f;
    }
    if (lighter_ && step > 0)
        each_lighter(step, [&](std::string_view key, double value) {
            if (key == "object_detail_distance" && (!out || *out > value)) out = static_cast<float>(value);
        });
    return out;
}

std::vector<Held> Graphics::held(int step) const {
    std::vector<Held> out = held_;
    if (lighter_ && step > 0)
        each_lighter(step, [&](std::string_view key, double value) {
            const Value* v = value_named(key);
            if (!v) return;
            const Held h{v, *bits_of(*v, value)};
            const auto it = std::find_if(out.begin(), out.end(), [&](const Held& o) { return o.value == v; });
            if (it == out.end()) out.push_back(h);
            else *it = lighter_of(*it, h);
        });
    return out;
}

std::pair<std::int32_t, std::int32_t> drawn_size(double scale, std::int32_t out_width, std::int32_t out_height) {
    const auto side = [&](std::int32_t out) {
        const double drawn = scale > 1 ? out * scale / std::max(out_height, 1) : out * scale;
        const std::int32_t most = std::max(out / 16, 1), least = scale > 1 ? std::clamp((out + 47) / 48, 1, most) : 1;
        return std::clamp(static_cast<std::int32_t>(std::floor(drawn / 16 + 0.5)), least, most) * 16;
    };
    return {side(out_width), side(out_height)};
}

}  // namespace host::title
