// Host test of CodeText.cpp: the lines of a text, the coloured parts of Metal and Python code and of the settings, the indent of a new line.
#include "../CodeText.h"

#include <chrono>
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

static void python() {
    const auto p = [](std::u16string_view t) { return shown(t, CodeLanguage::Python); };
    CHECK(p(u"def made(name, why=None):  # note\n    return f\"{name}: 'x'\"") == "W[def] n[made] W[None] R[# note] W[return] S[f\"{name}: 'x'\"]");
    CHECK(p(u"class A(B):\n  @a.b\n  x = y @ z") == "W[class] n[A] D[@a.b]" && p(u"defx = classy; undef made").empty());
    CHECK(p(u"x = 0x1F + 1_000 - 2.5e-3 + .5 if y else 'a\\'b'") == "N[0x1F] N[1_000] N[2.5e-3] N[.5] W[if] W[else] S['a\\'b']");
    CHECK(p(u"'open\nx = 'b' # '") == "S['open] S['b'] R[# ']" && p(u"rb'\\'' + Rx'c'") == "S[rb'\\''] S['c']");
    CHECK(p(u"\"\"\"a 'b'\n# c \"\" \"\"\" or ''") == "S[\"\"\"a 'b'|# c \"\" \"\"\"] W[or] S['']");
    CHECK(p(u"''' never ' closed '' \nx") == "S[''' never ' closed '' |x]" && p(u"\"") == "S[\"]" && p(u"'''") == "S[''']" && p(u"'\\") == "S['\\]");
    CHECK(p(u"'''a''") == "S['''a'']" && p(u"'''a''''b'") == "S['''a'''] S['b']" && p(u"").empty() && p(u"\u0645 x").empty());
    // A part of a text: what stands above it says whether it begins in a string.
    const std::u16string t = u"# it's\nx = '''a\nb # c\nif'''\nif y:\n";
    const size_t b = t.find(u"b #"), in_string = t.find(u"if'"), code = t.find(u"if y");
    CHECK(shown(t, CodeLanguage::Python, b, in_string) == "S[b # c|if''']" && shown(t, CodeLanguage::Python, b) == "S[b # c|if'''] W[if]");
    CHECK(shown(t, CodeLanguage::Python, in_string) == "S[if'''] W[if]" && shown(t, CodeLanguage::Python, code) == "W[if]");
    CHECK(shown(t, CodeLanguage::Python, 7) == "S['''a|b # c|if'''] W[if]");
    CHECK(color_spans(t, 5, 5, CodeLanguage::Python).empty() && color_spans(t, 99, 200, CodeLanguage::Python).empty());
    // A screen at the end of a text as long as the longest script of the app.
    std::u16string script;
    while (script.size() < 1200000) script += u"def a(b, c):\n    '''It's one.'''\n    return {\"x\": b, 'y': c}  # don't\n";
    const auto began = std::chrono::steady_clock::now();
    const size_t spans = color_spans(script, script.size() - 79 * 40, script.size(), CodeLanguage::Python).size();
    std::printf("a screen at the end of 1.2 million characters of Python: %.1f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    CHECK(spans > 200);
}

static void settings() {
    const auto s = [](std::u16string_view t) { return shown(t, CodeLanguage::Settings); };
    CHECK(s(u"# note\nGTA6RT_GPU = metal # why\nGTA6RT_X=a#b") == "R[# note] n[GTA6RT_GPU ] S[ metal ] R[# why] n[GTA6RT_X] S[a#b]");
    CHECK(s(u"no equals sign").empty() && s(u"# a = b") == "R[# a = b]" && s(u"\n\n").empty());
}

static void indents() {
    const auto in = [](std::u16string_view t, size_t at, CodeLanguage language = CodeLanguage::Metal) { return indent_at(t, at, language); };
    CHECK(in(u"    x = 1;", 10) == u"    " && in(u"a\n\t  b", 6) == u"\t  " && in(u"a\n  b", 1).empty() && in(u"      x", 3) == u"   ");
    CHECK(in(u"", 0).empty() && in(u"  \n", 3).empty() && in(u"  x", 99) == u"  ");
    CHECK(in(u"  if (x) {  ", 11) == u"      " && in(u"  a: ", 5) == u"  " && in(u"  {", 1) == u" " && in(u"{", 1, CodeLanguage::Settings).empty());
    CHECK(in(u"  def f():", 10, CodeLanguage::Python) == u"      " && in(u"  x = {", 7, CodeLanguage::Python) == u"  " && in(u"  :", 2, CodeLanguage::Python) == u"  ");
}

int main() {
    lines();
    metal();
    python();
    settings();
    indents();
    std::printf("code_text_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
