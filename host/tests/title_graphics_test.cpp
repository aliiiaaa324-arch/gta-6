// Host test of title_graphics.cpp: what a choice writes into the title's settings block, and that the title gets its own values back.
#include "../src/title_graphics.h"

#include <cstdio>
#include <cstring>
#include <vector>

using namespace host::title;

static int g_failed = 0, g_checks = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

namespace {

constexpr int kSunShadows = 0x4A0, kGi = 0x4A8, kGrass = 0x518, kDetail = 0x524, kBlur = 0x56C, kLocalRays = 0x58C, kHeight = 0x658, kUpscaling = 0x594;

struct Block {
    std::vector<std::uint8_t> bytes = std::vector<std::uint8_t>(kSettingsBlock + 16, 0xEE);
    std::uint8_t* data() { return bytes.data(); }
    int word(int at) const { int v; std::memcpy(&v, &bytes[at], 4); return v; }
    float real(int at) const { float v; std::memcpy(&v, &bytes[at], 4); return v; }
    void word(int at, int v) { std::memcpy(&bytes[at], &v, 4); }
    void real(int at, float v) { std::memcpy(&bytes[at], &v, 4); }
};

Block console() {
    Block b;
    b.word(kSunShadows, 1), b.word(kGi, 1), b.real(kGrass, 1), b.real(kDetail, 1), b.bytes[kBlur] = 1, b.word(kLocalRays, 0), b.word(kHeight, 1080), b.word(kUpscaling, 2);
    return b;
}

}  // namespace

int main() {
    {  // the title's own: not a byte changes
        Graphics g;
        CHECK(g.choose("game").empty() && g.choose("").empty());
        Block b = console();
        const auto before = b.bytes;
        g.put(b.data());
        CHECK(b.bytes == before && g.kept().empty() && !g.detail_distance() && g.drawn_scale() == 0);
        CHECK(g.summary() == "the title's own");
    }
    {  // the presets
        for (const char* name : {"light", "lightest"}) {  // and "game": the names ios/App/Options.cpp hands over
            Graphics g;
            CHECK(g.choose(name).empty());
            Block b = console();
            g.put(b.data());
            CHECK(b.word(kSunShadows) == 0 && b.word(kGi) == 0 && b.real(kGrass) == 0.25f && b.bytes[kBlur] == 0);
            CHECK(b.bytes[kBlur + 1] == 0xEE && b.word(kHeight) == 1080 && b.word(kLocalRays) == 0 && b.word(kUpscaling) == 2);
            for (std::size_t i = kSettingsBlock; i < b.bytes.size(); ++i) CHECK(b.bytes[i] == 0xEE);
            CHECK(g.detail_distance() && *g.detail_distance() == b.real(kDetail) && b.real(kDetail) < 1);
        }
        Graphics light, lightest;
        light.choose("light"), lightest.choose("lightest");
        CHECK(lightest.drawn_scale() == 0.5 && light.drawn_scale() > 0.5 && light.drawn_scale() < 2.0 / 3);
    }
    {  // single values, after a preset and alone; what cannot be taken is named and leaves the rest as it is
        Graphics g;
        CHECK(g.choose("light; grass_lod = 0.75, motion_blur=on;render_scale=0.75") == "");
        Block b = console();
        g.put(b.data());
        CHECK(b.real(kGrass) == 0.75f && b.bytes[kBlur] == 1 && b.word(kGi) == 0 && g.drawn_scale() == 0.75);
        CHECK(g.choose("grass_lod=9;resolution=720;rt_local_shadows=high;global_illumination_quality=ultra;fast;render_scale=2;motion_blur=;decal_quality=1x;tree_quality=high") ==
              "grass_lod=9; resolution=720; rt_local_shadows=high; global_illumination_quality=ultra; fast; render_scale=2; motion_blur=; decal_quality=1x");
        CHECK(g.summary() == "tree_quality 2");
    }
    {  // the words of the app's menu (ios/App/Options.cpp): each is taken, and the last one for a thing counts
        const auto held = [](const Graphics& g) {
            std::string out;
            for (const Held& h : g.held()) out += (out.empty() ? "" : ", ") + text_of(h);
            return out;
        };
        Graphics g;
        for (const char* size : {"240p", "270p", "360p", "480p", "540p", "720p"})
            for (const char* many : {"fewest", "few", "half", "all"})
                for (const char* shadows : {"off", "near", "all"})
                    for (const char* far : {"least", "simplest", "simple", "all"})
                        CHECK(g.choose(std::string("lightest;size=") + size + ";people=" + many + ";cars=" + many + ";sun_shadows=" + shadows + ";far_models=" + far).empty());
        CHECK(g.choose("size=360p") == "" && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(640, 368));  // at most three times enlarged
        CHECK(drawn_size(g.drawn_scale(), 1280, 720) == std::pair(640, 368) && g.summary() == "render_lines 360");
        CHECK(g.choose("size=270p") == "" && drawn_size(g.drawn_scale(), 1280, 720) == std::pair(480, 272) && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(640, 368));
        CHECK(g.choose("size=240p") == "" && drawn_size(g.drawn_scale(), 1280, 720) == std::pair(432, 240) && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(640, 368));
        for (const auto& [w, h] : {std::pair(1280, 720), std::pair(1920, 1080), std::pair(2560, 1440), std::pair(1600, 736)})
            for (int lines = 240; lines <= 1080; ++lines) {
                const auto [width, height] = drawn_size(lines, w, h);
                if (!(width * 3 >= w && height * 3 >= h && width <= w && height <= h && width % 16 == 0 && height % 16 == 0)) CHECK(!"a size MetalFX refuses");
            }
        CHECK(g.choose("size=480p") == "" && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(848, 480) && drawn_size(g.drawn_scale(), 1280, 720) == std::pair(848, 480));
        CHECK(g.choose("size=540p") == "" && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(960, 544) && drawn_size(g.drawn_scale(), 1280, 720) == std::pair(960, 544));
        CHECK(g.choose("size=720p") == "" && drawn_size(g.drawn_scale(), 1920, 1080) == std::pair(1280, 720) && drawn_size(g.drawn_scale(), 1280, 720) == std::pair(1280, 720));
        CHECK(drawn_size(1080, 1280, 720) == std::pair(1280, 720) && drawn_size(360, 0, 0) == std::pair(16, 16));  // never above the output
        CHECK(g.choose("people=few;cars=fewest") == "" && held(g) == "people 0.25, people2 0.25, scenario_people 0.5, scenario2 0.5, traffic 0, parked 0.25");
        CHECK(g.choose("people=few;cars=half;people=all") == "" && held(g) == "traffic 0.5, parked 0.5");
        CHECK(g.choose("sun_shadows=off;sun_shadows=near") == "" && held(g) == "cascades 241, cascade_dist 0.5, sun_half 1");
        CHECK(g.choose("indirect_light=off") == "" && held(g) == "indirect 0" && g.choose("indirect_light=off;indirect_light=on") == "" && held(g).empty());
        CHECK(g.choose("lamps=off;lamps=near") == "" && held(g) == "lamp_views 3, lamp_distance 0.6");
        CHECK(g.choose("lightest;far_models=all;lamps=all") == "" && held(g) == "decal_dist 0.3, far_faces 5, queue_mask 0, sun_half 1");
        CHECK(g.choose("lightest;far_models=all") == "" && held(g) == "lamp_views 1, lamp_distance 0, decal_dist 0.3, far_faces 5, queue_mask 0, sun_half 1" && !g.detail_distance());
        CHECK(g.choose("far_models=least") == "" && *g.detail_distance() == 0.25f &&
              held(g) == "lod0 0.45, lod1 0.45, lod2 0.45, lod3 0.45, lod4 0.45, lod5 0.45, lod6 0.45, people_lod 0.4, vehicle_lod 0.4");
        CHECK(g.choose("game") == "" && held(g).empty());
        // Too heavy a scene: only what is asked to get lighter does, and nothing gets heavier than chosen by it.
        const auto lighter = [](const Graphics& g, int step) {
            std::string out;
            for (const Held& h : g.held(step)) out += (out.empty() ? "" : ", ") + text_of(h);
            return out;
        };
        CHECK(g.choose("game") == "" && lighter(g, 3).empty() && !g.detail_distance(3));
        CHECK(g.choose("lighter=on") == "" && lighter(g, 0).empty() && !g.detail_distance(0) && *g.detail_distance(1) == 0.35f);
        CHECK(lighter(g, 1) == "lod0 0.8, lod1 0.8, lod2 0.8, lod3 0.8, lod4 0.8, lod5 0.8, lod6 0.8, people_lod 0.7, vehicle_lod 0.7");
        CHECK(lighter(g, 3) == lighter(g, 9) && lighter(g, 3).find("cascades 241, cascade_dist 0.5, lamp_views 3, lamp_distance 0.6") != std::string::npos);
        CHECK(g.choose("lightest;lighter=on;far_models=simplest;lamps=off;sun_shadows=near") == "" && *g.detail_distance(1) == 0.25f);
        CHECK(lighter(g, 1).find("lod3 0.6") != std::string::npos && lighter(g, 1).find("people_lod 0.5") != std::string::npos);
        CHECK(lighter(g, 3).find("lod3 0.5") != std::string::npos && lighter(g, 3).find("lamp_views 1, lamp_distance 0,") != std::string::npos && lighter(g, 3).find("cascades 241") != std::string::npos);
        CHECK(g.choose("lightest;lighter=on;far_models=least;lamps=off;sun_shadows=near") == "" && lighter(g, 3).find("lod3 0.45") != std::string::npos &&
              lighter(g, 3).find("vehicle_lod 0.4") != std::string::npos);
        CHECK(g.choose("lighter=on;lighter=off") == "" && lighter(g, 2).empty() && g.choose("lighter=2") == "lighter=2");
        CHECK(g.choose("lightest;cuts=off") == "" && g.summary().find("water_reflection_ssr") == std::string::npos);
        CHECK(g.choose("lightest;cuts=on") == "" && g.summary().find("water_reflection_ssr 0") != std::string::npos &&
              g.summary().find("directional_screen_space_shadow_quality 0") != std::string::npos && g.summary().find("texture_level_bias 1") != std::string::npos);
        CHECK(g.choose("render_lines=239;cuts=2") == "render_lines=239; cuts=2");
        CHECK(g.choose("people=9;cars=some;traffic=0.5;size=100p") == "people=9; cars=some; size=100p" && held(g) == "traffic 0.5");
    }
    {  // back to the title's own while it runs
        Graphics g;
        g.choose("lightest");
        Block b = console();
        g.put(b.data());
        CHECK(g.summary().find("grass_lod 0.25 (the title's 1)") != std::string::npos);
        g.choose("game");
        g.put(b.data());
        CHECK(b.bytes == console().bytes && *g.detail_distance() == 1.0f);
    }
    {  // and at a later start, when the title has read our values back from its own file; what the player changed there since stays
        Graphics first;
        first.choose("lightest");
        Block b = console();
        first.put(b.data());
        Graphics later;
        later.recall(first.kept());
        later.choose("game");
        Block read = b;
        read.bytes[kBlur] = 1;
        later.put(read.data());
        CHECK(read.bytes == console().bytes && later.kept() == first.kept());
        Graphics again;
        again.recall(first.kept());
        again.choose("light");
        Block second = b;
        again.put(second.data());
        again.choose("game");
        again.put(second.data());
        CHECK(second.real(kGrass) == 1.0f && second.real(kDetail) == 1.0f && second.bytes[kBlur] == 1);
    }
    {  // a file that is not ours
        Graphics g;
        g.recall("grass_lod\nnothing 1 2\ngrass_lod zz 3\n\x01\x02 3f800000 3f000000\ngrass_lod 3f800000 3e800000 and more\n");
        CHECK(g.kept() == "grass_lod 3f800000 3e800000\n");
    }
    CHECK((drawn_size(0.5, 1920, 1080) == std::pair<std::int32_t, std::int32_t>{960, 544}));
    CHECK((drawn_size(0.58, 1920, 1080) == std::pair<std::int32_t, std::int32_t>{1120, 624}));
    CHECK((drawn_size(1, 1920, 1080) == std::pair<std::int32_t, std::int32_t>{1920, 1072}));
    CHECK((drawn_size(0.25, 20, 1) == std::pair<std::int32_t, std::int32_t>{16, 16}));
    std::printf("title_graphics_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
