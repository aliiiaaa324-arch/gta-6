#include "CodeText.h"

#include <algorithm>
#include <iterator>

namespace via::app {
namespace {

using View = std::u16string_view;

bool digit(char16_t c) { return c >= u'0' && c <= u'9'; }
bool letter(char16_t c) { return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || c == u'_'; }

// "0x1F", "2.5e-3f".
size_t number_end(View text, size_t at) {
    size_t end = at + 1;
    while (end < text.size() && (digit(text[end]) || letter(text[end]) || text[end] == u'.' ||
                                 ((text[end] == u'+' || text[end] == u'-') && (text[end - 1] == u'e' || text[end - 1] == u'E') && !text.substr(at).starts_with(u"0x"))))
        ++end;
    return end;
}

constexpr View kWords[] = {
    u"alignas", u"as_type", u"auto", u"break", u"case", u"class", u"const", u"constant", u"constexpr", u"continue", u"decltype", u"default",
    u"device", u"discard_fragment", u"do", u"else", u"enum", u"false", u"for", u"fragment", u"if", u"inline", u"kernel", u"mesh", u"namespace",
    u"object", u"object_data", u"operator", u"private", u"public", u"ray_data", u"reinterpret_cast", u"return", u"sizeof", u"static",
    u"static_cast", u"struct", u"switch", u"template", u"thread", u"threadgroup", u"threadgroup_imageblock", u"true", u"typedef", u"typename",
    u"union", u"unsigned", u"using", u"vertex", u"void", u"volatile", u"while"};
constexpr View kTypes[] = {u"bool", u"char", u"uchar", u"short", u"ushort", u"int", u"uint", u"long", u"ulong", u"half", u"float", u"bfloat", u"size_t"};
constexpr View kTypePrefixes[] = {u"packed_", u"atomic_", u"texture1d", u"texture2d", u"texture3d", u"texturecube", u"texture_buffer", u"depth2d", u"depthcube",
                                  u"sampler", u"spvUnsafeArray", u"spvDescriptor", u"mesh_grid_properties", u"acceleration_structure", u"command_buffer"};

// "float", "float4", "float4x4".
bool is_type(View w) {
    if (std::any_of(std::begin(kTypePrefixes), std::end(kTypePrefixes), [&](View p) { return w.starts_with(p); })) return true;
    size_t end = w.size();
    if (end > 3 && digit(w[end - 1]) && w[end - 2] == u'x' && digit(w[end - 3])) end -= 3;
    else if (end > 1 && digit(w[end - 1])) end -= 1;
    return std::find(std::begin(kTypes), std::end(kTypes), w.substr(0, end)) != std::end(kTypes);
}

void metal_spans(View text, size_t at, size_t to, std::vector<ColorSpan>* out) {
    const auto add = [&](size_t from, size_t end, CodeColor c) { out->push_back({from, end - from, c}); };
    const auto find = [&](View what, size_t from) { return std::min(text.find(what, from), text.size()); };
    if (at) {
        const size_t open = text.rfind(u"/*", at - 1), close = text.rfind(u"*/", at - 1);
        if (open != View::npos && (close == View::npos || close < open)) {
            const size_t end = std::min(find(u"*/", at) + 2, text.size());
            add(at, end, CodeColor::Remark);
            at = end;
        }
    }
    bool line_start = true;
    while (at < to) {
        const char16_t c = text[at], next = at + 1 < text.size() ? text[at + 1] : u'\0';
        size_t end = at + 1;
        if (c == u'\n') {
            line_start = true;
        } else if (c == u' ' || c == u'\t') {
        } else if (c == u'/' && next == u'/') {
            add(at, end = find(u"\n", at), CodeColor::Remark);
        } else if (c == u'/' && next == u'*') {
            add(at, end = std::min(find(u"*/", at + 2) + 2, text.size()), CodeColor::Remark);
        } else if (c == u'#' && line_start) {
            while (end < text.size() && (letter(text[end]) || text[end] == u' ')) ++end;
            add(at, end, CodeColor::Directive);
        } else if (c == u'"') {
            while (end < text.size() && text[end] != u'"' && text[end] != u'\n') end += text[end] == u'\\' ? 2 : 1;
            end = std::min(end, text.size());
            if (end < text.size() && text[end] == u'"') ++end;
            add(at, end, CodeColor::String);
        } else if (digit(c) || (c == u'.' && digit(next))) {
            add(at, end = number_end(text, at), CodeColor::Number);
        } else if (letter(c)) {
            while (end < text.size() && (letter(text[end]) || digit(text[end]))) ++end;
            const View w = text.substr(at, end - at);
            if (std::binary_search(std::begin(kWords), std::end(kWords), w)) add(at, end, CodeColor::Word);
            else if (is_type(w)) add(at, end, CodeColor::Type);
        }
        if (c != u'\n' && c != u' ' && c != u'\t') line_start = false;
        at = end;
    }
}

constexpr View kPythonWords[] = {
    u"False", u"None", u"True", u"and", u"as", u"assert", u"async", u"await", u"break", u"class", u"continue", u"def", u"del", u"elif", u"else",
    u"except", u"finally", u"for", u"from", u"global", u"if", u"import", u"in", u"is", u"lambda", u"nonlocal", u"not", u"or", u"pass", u"raise",
    u"return", u"try", u"while", u"with", u"yield"};

// The end of the Python string whose quotes are at `at`. One of several lines ends with the text when nothing closes it; one of a single
// line ends with its line.
size_t python_string_end(View text, size_t at) {
    const char16_t quote = text[at];
    const bool lines = at + 2 < text.size() && text[at + 1] == quote && text[at + 2] == quote;
    const char16_t stops[] = {quote, u'\\', u'\n'};
    for (size_t end = at + (lines ? 3 : 1);;) {
        end = text.find_first_of(View(stops, lines ? 2 : 3), end);
        if (end == View::npos) return text.size();
        if (text[end] == u'\n') return end;
        if (text[end] == u'\\') end += 2;
        else if (!lines) return end + 1;
        else if (text.substr(end, 3) == text.substr(at, 3)) return end + 3;
        else ++end;
    }
}

void python_spans(View text, size_t from, size_t to, std::vector<ColorSpan>* out) {
    const auto add = [&](size_t start, size_t end, CodeColor c) { out->push_back({start, end - start, c}); };
    size_t at = 0;
    while ((at = std::min(text.find_first_of(u"\"'#", at), text.size())) < from) {  // a string that began above and goes on here
        at = text[at] == u'#' ? std::min(text.find(u'\n', at), text.size()) : python_string_end(text, at);
        if (at <= from) continue;
        add(from, at, CodeColor::String);
        from = at;
    }
    at = from;
    bool line_start = true;
    while (at < to) {
        const char16_t c = text[at], next = at + 1 < text.size() ? text[at + 1] : u'\0';
        size_t end = at + 1;
        if (c == u'#') {
            add(at, end = std::min(text.find(u'\n', at), text.size()), CodeColor::Remark);
        } else if (c == u'"' || c == u'\'') {
            add(at, end = python_string_end(text, at), CodeColor::String);
        } else if (c == u'@' && line_start) {
            while (end < text.size() && (letter(text[end]) || digit(text[end]) || text[end] == u'.')) ++end;
            add(at, end, CodeColor::Directive);
        } else if (digit(c) || (c == u'.' && digit(next))) {
            add(at, end = number_end(text, at), CodeColor::Number);
        } else if (letter(c)) {
            while (end < text.size() && (letter(text[end]) || digit(text[end]))) ++end;
            const View w = text.substr(at, end - at), before = out->empty() ? View() : text.substr(out->back().at, out->back().size);
            if (end < text.size() && w.size() <= 2 && (text[end] == u'"' || text[end] == u'\'') && w.find_first_not_of(u"rRbBfFuU") == View::npos)
                add(at, end = python_string_end(text, end), CodeColor::String);  // r"", b'', f"" and the like
            else if (std::binary_search(std::begin(kPythonWords), std::end(kPythonWords), w)) add(at, end, CodeColor::Word);
            else if ((before == u"def" || before == u"class") && out->back().at + before.size() + 1 == at) add(at, end, CodeColor::Name);
        }
        if (c == u'\n') line_start = true;
        else if (c != u' ' && c != u'\t') line_start = false;
        at = end;
    }
}

void settings_spans(View text, size_t at, size_t to, std::vector<ColorSpan>* out) {
    while (at < to) {
        const size_t end = std::min(text.find(u'\n', at), text.size());
        const View line = text.substr(at, end - at);
        size_t remark = 0;
        while (remark < line.size() && !(line[remark] == u'#' && (remark == 0 || line[remark - 1] == u' ' || line[remark - 1] == u'\t'))) ++remark;
        const size_t equals = std::min(line.find(u'='), remark);
        if (equals < remark) {
            out->push_back({at, equals, CodeColor::Name});
            out->push_back({at + equals + 1, remark - equals - 1, CodeColor::String});
        }
        if (remark < line.size()) out->push_back({at + remark, line.size() - remark, CodeColor::Remark});
        at = end + 1;
    }
}

}  // namespace

void LineIndex::build(View text) {
    starts_.assign(1, 0);
    size_ = text.size();
    for (size_t at = text.find(u'\n'); at != View::npos; at = text.find(u'\n', at + 1)) starts_.push_back(at + 1);
}

size_t LineIndex::line_at(size_t offset) const {
    return static_cast<size_t>(std::upper_bound(starts_.begin(), starts_.end(), offset) - starts_.begin());
}

size_t LineIndex::start_of(size_t line) const { return starts_[std::clamp<size_t>(line, 1, starts_.size()) - 1]; }
size_t LineIndex::end_of(size_t line) const { return line < starts_.size() ? starts_[std::max<size_t>(line, 1)] - 1 : size_; }

std::vector<ColorSpan> color_spans(View text, size_t from, size_t to, CodeLanguage language) {
    std::vector<ColorSpan> out;
    to = std::min(to, text.size());
    if (from >= to) return out;
    if (language == CodeLanguage::Metal) metal_spans(text, from, to, &out);
    else if (language == CodeLanguage::Python) python_spans(text, from, to, &out);
    else settings_spans(text, from, to, &out);
    return out;
}

std::u16string indent_at(View text, size_t offset, CodeLanguage language) {
    offset = std::min(offset, text.size());
    const size_t before = offset ? text.rfind(u'\n', offset - 1) : View::npos;
    const size_t start = before == View::npos ? 0 : before + 1;
    size_t end = start;
    while (end < offset && (text[end] == u' ' || text[end] == u'\t')) ++end;
    size_t last = offset;
    while (last > end && (text[last - 1] == u' ' || text[last - 1] == u'\t')) --last;
    const char16_t opens = language == CodeLanguage::Python ? u':' : u'{';
    const bool block = language != CodeLanguage::Settings && last > end && text[last - 1] == opens;
    return std::u16string(text.substr(start, end - start)) + (block ? u"    " : u"");
}

}  // namespace via::app
