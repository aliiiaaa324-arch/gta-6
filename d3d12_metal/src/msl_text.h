#pragma once

// Shader store rows that hold Metal source text instead of a metallib, for a device whose store was built without Apple's shader
// tools (the iPhone; shaderc_msl's --text mode writes them). The manifest's library column names the file:
//   NAME.msl   the text
//   NAME.mslz  "MSLZ", the text's size (u32, little endian), a zlib stream of the text
// A pixel shader's integer-output entries are in the same text (namespace o<code>, metal/src/mtl_pipeline.mm fragment_of).

#include "shader_library.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace leonida::msl_text {

inline constexpr std::size_t kHeaderBytes = 8;
inline constexpr std::size_t kMaxTextBytes = std::size_t(256) << 20;

inline bool is_packed(std::string_view path) { return path.ends_with(".mslz"); }
inline bool is_text(std::string_view path) { return path.ends_with(".msl") || is_packed(path); }

// The size of the text in `path`, from the file's size or header alone; 0 and `error` when the file is missing, empty or not a
// text file of the store.
inline std::size_t text_bytes(const std::string& path, std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = std::string(why) + ": " + path;
        return std::size_t(0);
    };
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return fail("MSL text missing");
    const std::streamoff size = in.tellg();
    if (size <= 0) return fail("MSL text empty");
    if (!is_packed(path)) return std::size_t(size);
    char head[kHeaderBytes];
    in.seekg(0);
    if (!in.read(head, sizeof head) || std::memcmp(head, "MSLZ", 4) != 0) return fail("not a packed MSL text");
    const auto* u = reinterpret_cast<const std::uint8_t*>(head) + 4;
    const std::size_t n = std::size_t(u[0]) | std::size_t(u[1]) << 8 | std::size_t(u[2]) << 16 | std::size_t(u[3]) << 24;
    if (!n || n > kMaxTextBytes) return fail("packed MSL text with an impossible size");
    return n;
}

inline bool read(const std::string& path, std::string& text, std::string* error) {
    const std::size_t want = text_bytes(path, error);
    if (!want) return false;
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = in ? std::streamoff(in.tellg()) : 0;
    if (size > 0) in.seekg(0);
    if (!is_packed(path)) {
        text.resize(want);
        if (size == std::streamoff(want) && in.read(text.data(), size)) return true;
    } else if (size > std::streamoff(kHeaderBytes)) {
        std::vector<std::uint8_t> packed(static_cast<std::size_t>(size)), out;
        if (in.read(reinterpret_cast<char*>(packed.data()), size) &&
            zlib_inflate(std::span<const std::uint8_t>(packed).subspan(kHeaderBytes), out, want) && out.size() == want) {
            text.assign(out.begin(), out.end());
            return true;
        }
    }
    text.clear();
    if (error) *error = "MSL text damaged: " + path;
    return false;
}

// The text for a dual-source-blend pipeline: what the recipe's dual_source pass does to the SPIR-V (the output at Location 1 is
// blend source 1). A shader without outputs at both locations is left alone, as there. False: no fragment output struct.
inline bool dual_source(std::string& text) {
    const std::size_t at = text.find("struct main0_out\n{");
    const std::size_t end = at == std::string::npos ? at : text.find("\n};", at);
    if (end == std::string::npos) return false;
    constexpr std::string_view source0 = "[[color(0)]]", source1 = "[[color(1)]]";
    const std::size_t a = text.find(source0, at), b = text.find(source1, at);
    if (a < end && b < end) text.replace(b, source1.size(), "[[color(0), index(1)]]");
    return true;
}

}  // namespace leonida::msl_text
