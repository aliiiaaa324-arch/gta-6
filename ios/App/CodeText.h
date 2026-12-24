#pragma once

// What the code editor (UI/CodeTextView.h) has to know about a text: where its lines start, and which parts of it have a colour.
// Offsets are UTF-16 units, as UIKit counts them. Plain C++: tests/code_text_test.cpp runs anywhere.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace via::app {

class LineIndex {
public:
    void build(std::u16string_view text);
    size_t count() const { return starts_.size(); }         // a text has one line more than it has newlines
    size_t line_at(size_t offset) const;                    // from 1
    size_t start_of(size_t line) const;                     // of a line past the end: the last one's
    size_t end_of(size_t line) const;                       // without its newline

private:
    std::vector<size_t> starts_ = std::vector<size_t>(1);
    size_t size_ = 0;
};

enum class CodeLanguage : uint8_t { Metal, Settings, Python };
enum class CodeColor : uint8_t { Remark, Word, Type, Number, String, Directive, Name };
struct ColorSpan {
    size_t at = 0, size = 0;
    CodeColor color = CodeColor::Remark;
};
// The coloured parts of text[from, to), which begins at the start of a line. The text before it says whether it begins inside a comment or
// a string of several lines.
std::vector<ColorSpan> color_spans(std::u16string_view text, size_t from, size_t to, CodeLanguage language);

// What a new line that is typed at `offset` begins with: the spaces and tabs of the line before it, and more after the start of a block.
std::u16string indent_at(std::u16string_view text, size_t offset, CodeLanguage language);

}  // namespace via::app
