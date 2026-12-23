// Host test of CodeText.cpp: the lines of a text, the coloured parts of Metal code and of the settings, the indent of a new line.
#include "../CodeText.h"

#include <cstdio>
#include <string>

using namespace via::app;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

// The coloured parts as "R[// x] W[return] ...".
static std::string shown(std::u16string_view text, CodeLanguage language, size_t from = 0, size_t to = std::u16string_view::npos) {
    std::string out;
    for (const ColorSpan& s : color_spans(text, from, to, language)) {
        out += out.empty() ? "" : " ";
        out += "RWTNSDn"[static_cast<int>(s.color)];
        out += '[';
        for (char16_t c : text.substr(s.at, s.size)) out += c == u'\n' ? '|' : static_cast<char>(c < 128 ? c : '?');
        out += ']';
    }
    return out;
}

static void lines() {
    LineIndex i;
    CHECK(i.count() == 1 && i.line_at(0) == 1 && i.start_of(1) == 0 && i.end_of(1) == 0);
    i.build(u"ab\n\ncd");
    CHECK(i.count() == 3);
    CHECK(i.line_at(0) == 1 && i.line_at(2) == 1 && i.line_at(3) == 2 && i.line_at(4) == 3 && i.line_at(6) == 3 && i.line_at(99) == 3);
    CHECK(i.start_of(1) == 0 && i.start_of(2) == 3 && i.start_of(3) == 4 && i.start_of(0) == 0 && i.start_of(9) == 4);
    CHECK(i.end_of(1) == 2 && i.end_of(2) == 3 && i.end_of(3) == 6 && i.end_of(9) == 6);
    i.build(u"x\n");
    CHECK(i.count() == 2 && i.start_of(2) == 2 && i.end_of(2) == 2 && i.line_at(2) == 2);
}

static void metal() {
    const auto m = [](std::u16string_view t) { return shown(t, CodeLanguage::Metal); };
    CHECK(m(u"kernel void main0(device float4* o [[buffer(0)]]) {") == "W[kernel] W[void] W[device] T[float4] N[0]");
    CHECK(m(u"  return x * 0.5f + 1e-3 - 0xffu; // half") == "W[return] N[0.5f] N[1e-3] N[0xffu] R[// half]");
    CHECK(m(u"0x1e+2") == "N[0x1e] N[2]");
    CHECK(m(u"a.x4 = float4x4(1) * float3x2(2) + myfloat + floaty;") == "T[float4x4] N[1] T[float3x2] N[2]");
    CHECK(m(u"  #include <metal_stdlib>\n x # y") == "D[#include ]");
    CHECK(m(u"/* a\n b */ if (x) /**/ y") == "R[/* a| b */] W[if] R[/**/]");
    CHECK(m(u"/* never closed") == "R[/* never closed]" && m(u"// end") == "R[// end]");
    CHECK(m(u"\"a \\\" b\" 1") == "S[\"a \\\" b\"] N[1]" && m(u"\"open\n#if 1") == "S[\"open] D[#if ] N[1]" && m(u"\"\\") == "S[\"\\]");
    CHECK(m(u"packed_float3 p; texture2d<half> t; spvDescriptorSetBuffer0 d;") == "T[packed_float3] T[texture2d] T[half] T[spvDescriptorSetBuffer0]");
    CHECK(m(u"").empty() && m(u"\u0645\u0631\u062d\u0628\u0627 x").empty());
    // A part of a text: inside a comment that began above it, and after one that ended.
    const std::u16string t = u"/* a\nb\nc */ int x;\nint y;\n";
    CHECK(shown(t, CodeLanguage::Metal, 5, 7) == "R[b|c */]");
    CHECK(shown(t, CodeLanguage::Metal, 7) == "R[c */] T[int] T[int]");
    CHECK(shown(t, CodeLanguage::Metal, 19) == "T[int]");
    CHECK(color_spans(t, 5, 5, CodeLanguage::Metal).empty() && color_spans(t, 99, 200, CodeLanguage::Metal).empty());
}

static void settings() {
    const auto s = [](std::u16string_view t) { return shown(t, CodeLanguage::Settings); };
    CHECK(s(u"# note\nGTA6RT_GPU = metal # why\nGTA6RT_X=a#b") == "R[# note] n[GTA6RT_GPU ] S[ metal ] R[# why] n[GTA6RT_X] S[a#b]");
    CHECK(s(u"no equals sign").empty() && s(u"# a = b") == "R[# a = b]" && s(u"\n\n").empty());
}

static void indents() {
    const auto in = [](std::u16string_view t, size_t at) { return std::u16string(indent_at(t, at)); };
    CHECK(in(u"    x = 1;", 10) == u"    " && in(u"a\n\t  b", 6) == u"\t  " && in(u"a\n  b", 1).empty() && in(u"      x", 3) == u"   ");
    CHECK(in(u"", 0).empty() && in(u"  \n", 3).empty() && in(u"  x", 99) == u"  ");
}

int main() {
    lines();
    metal();
    settings();
    indents();
    std::printf("code_text_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
