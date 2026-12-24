#pragma once

// The title's own graphics settings (build 1.0.2.1): where each lies in the block its settings manager applies, and the values a choice
// ("lightest", "light", "game", "grass_lod=0.5;…") gives them. title_fixes.cpp brings a block here just before the title takes it.
//
// Plain C++: host/tests/title_graphics_test.cpp runs on Linux and macOS.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace host::title {

inline constexpr std::size_t kSettingsBlock = 0x6F8;

class Graphics {
public:
    // What an earlier run left behind (kept()): the title saves some of its settings itself, so a value of ours comes back as its own.
    void recall(std::string_view kept);
    std::string kept() const;

    // Presets and key=value pairs, separated by ';' or ','; a later one wins. Returns what it did not take ("" = all).
    std::string choose(std::string_view text);

    // Puts the chosen values into a block the title is about to apply, and the title's own back where a value of ours was before.
    void put(std::uint8_t* block);

    std::string summary() const;  // "grass_lod 0.25 (the title's 1), …"

    // The world's detail distance to hold: the title's start-up overwrites what its setting asked for.
    std::optional<float> detail_distance() const;
    double drawn_scale() const { return scale_; }  // the part of the output the title draws at before it is scaled up, 0: its own (0.6667)

private:
    struct Words {  // as they lie in the block
        std::optional<std::uint32_t> chosen, own, ours;
    };
    std::map<std::string, Words, std::less<>> words_;
    double scale_ = 0;
};

// In whole tiles of 16, as the title's render targets are.
std::pair<std::int32_t, std::int32_t> drawn_size(double scale, std::int32_t out_width, std::int32_t out_height);

}  // namespace host::title
