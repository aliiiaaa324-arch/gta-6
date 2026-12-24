#pragma once

// Changes of a text line by line, for the code pages (UI/CodeDesk.h): what a person changed, the part of a text around one line, to be sent
// to somebody, and the fix that comes back. Plain C++: tests/code_diff_test.cpp runs anywhere.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace via::app {

// Lines that follow each other and were taken out, put in, or both. Lines count from 1; with a count of 0 the line is the one behind the
// place.
struct CodeChange {
    size_t old_line = 1, old_count = 0;
    size_t new_line = 1, new_count = 0;
};
struct CodeChanges {
    std::vector<CodeChange> parts;
    size_t added = 0, removed = 0;
};
CodeChanges changes_between(std::string_view before, std::string_view now);

struct ShownLine {
    enum class Kind : uint8_t { Same, Added, Removed, Gap } kind = Kind::Same;  // Gap: lines that are left out here
    size_t line = 0;                                                            // in the changed text; of a removed one: in the original
    std::string text;
};
// The changes with `around` lines of the text before and behind each. At most `limit` lines, then a Gap ends it.
std::vector<ShownLine> shown_changes(std::string_view before, std::string_view now, const CodeChanges& changes, size_t around, size_t limit);

// The lines around one, with their numbers and a mark at that one: "> 12  code".
std::string excerpt(std::string_view text, size_t line, size_t around);
// The changes as `diff -u` writes them; fixes_in() reads them back.
std::string as_diff(std::string_view name, std::string_view before, std::string_view now, const CodeChanges& changes);

// The changes of one text in a message, whatever stands around them there.
struct CodeFix {
    struct Part {
        std::optional<size_t> line;  // where the text had it, when the message says so
        std::vector<std::string> before, now;
    };
    std::string name;  // of the text, "" when the message does not say it
    std::vector<Part> parts;
};
std::vector<CodeFix> fixes_in(std::string_view message);
// The text with the fix in it, which finds its lines also when they stand elsewhere by now. The same text when it has the fix already.
// False: the lines are not there, and `error` says which.
bool apply_fix(std::string_view text, const CodeFix& fix, std::string* out, std::string* error);

}  // namespace via::app
