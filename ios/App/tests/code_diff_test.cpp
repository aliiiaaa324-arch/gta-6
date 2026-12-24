// Host test of CodeDiff.cpp: the lines a change adds and takes out, against the shortest answer of a slower way, what is shown of them, and
// fixes that come in a message.
#include "../CodeDiff.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

using namespace via::app;

static int g_checks = 0, g_failed = 0;
#define CHECK(c) do { ++g_checks; if (!(c)) { ++g_failed; std::printf("FAILED line %d: %s\n", __LINE__, #c); } } while (0)

static std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find('\n', at), text.size());
        out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}
static std::string joined(const std::vector<std::string>& lines) {
    std::string out;
    for (const auto& l : lines) out += l + "\n";
    return out;
}

// The changed text again, from the original and the changes; "?" when the untouched lines are not the same in both.
static std::string rebuilt(const std::string& before, const std::string& now, const CodeChanges& c) {
    const auto a = split(before), b = split(now);
    std::vector<std::string> out;
    size_t i = 1;
    for (const CodeChange& p : c.parts) {
        for (; i < p.old_line; ++i) out.push_back(a[i - 1]);
        if (out.size() + 1 != p.new_line) return "?";
        i += p.old_count;
        for (size_t n = 0; n < p.new_count; ++n) out.push_back(b[p.new_line + n - 1]);
    }
    for (; i <= a.size(); ++i) out.push_back(a[i - 1]);
    return joined(out);
}

static size_t longest_common(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::vector<size_t> row(b.size() + 1), last;
    for (const auto& x : a) {
        last = row;
        for (size_t j = 0; j < b.size(); ++j) row[j + 1] = x == b[j] ? last[j] + 1 : std::max(last[j + 1], row[j]);
    }
    return row.back();
}

// "=1 a", "-2 b", "+2 c", "..." in one line.
static std::string shown(const std::string& before, const std::string& now, size_t around, size_t limit = 1000) {
    std::string out;
    for (const ShownLine& l : shown_changes(before, now, changes_between(before, now), around, limit))
        out += l.kind == ShownLine::Kind::Gap ? "... " : std::string(1, "=+-"[static_cast<int>(l.kind)]) + std::to_string(l.line) + l.text + " ";
    return out;
}

static double seconds(const std::string& before, const std::string& now, CodeChanges* c) {
    const auto began = std::chrono::steady_clock::now();
    *c = changes_between(before, now);
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

static std::string fixed(const std::string& text, const std::string& message, std::string* error = nullptr) {
    const auto fixes = fixes_in(message);
    std::string out, why;
    if (fixes.size() != 1) return "?";
    const bool ok = apply_fix(text, fixes[0], &out, &why);
    if (error) *error = why;
    return ok ? out : "!";
}

static void fixes() {
    const std::string text = "import os\n\n\ndef a(x):\n    y = x\n    return y\n\n\ndef b(x):\n    y = x\n    return y\n";
    const std::string message = "Here is the fix:\n\n```diff\n--- a/tools/maker.py\n+++ b/tools/maker.py\n@@ -9,3 +9,4 @@ def b(x):\n def b(x):\n-    y = x\n+    y = x + 1\n+    # one more\n     return y\n```\nSave it.\n- and try\n";
    const std::string good = "import os\n\n\ndef a(x):\n    y = x\n    return y\n\n\ndef b(x):\n    y = x + 1\n    # one more\n    return y\n";
    const auto one = fixes_in(message);
    CHECK(one.size() == 1 && one[0].name == "tools/maker.py" && one[0].parts.size() == 1 && one[0].parts[0].line == 9u);
    CHECK(fixed(text, message) == good && fixed(good, message) == good);
    CHECK(fixed("# new\n# lines\n" + text, message) == "# new\n# lines\n" + good);
    CHECK(fixed(text.substr(0, text.size() - 1), message) == good);

    // Without the lines around it, the number says which of two places is meant, or nothing does.
    const std::string bare = "+++ maker.py\n@@ -10 +10 @@\n-    y = x\n+    y = 2\n";
    CHECK(fixed(text, bare) == "import os\n\n\ndef a(x):\n    y = x\n    return y\n\n\ndef b(x):\n    y = 2\n    return y\n" && fixed(fixed(text, bare), bare) == fixed(text, bare));
    std::string why;
    CHECK(fixed(text, "@@ @@\n-    y = x\n+    y = 2\n", &why) == "!" && why == "its lines stand in 2 places and it does not say which");
    CHECK(fixes_in("@@ @@\n-a\n+b\n")[0].name.empty() && fixed("a\n", "@@ @@\n-a\n+b\n") == "b\n" && fixed("b\n", "@@ @@\n-a\n+b\n") == "b\n");
    CHECK(fixed(text, "+++ m.py\n@@ -4 +4 @@\n-    z = 1\n+    z = 2\n", &why) == "!" && why == "the text has no line \"z = 1\"");
    CHECK(fixed(text, "+++ m.py\n@@ -4 +4 @@\n def a(x):\n-    return y\n+    return x\n", &why) == "!" && why == "the text has its lines, but not together");

    // Only new lines, only lines that go, an empty text, and what programs do to the ends of lines.
    CHECK(fixed("a\nb\n", "+++ m\n@@ -1,0 +2 @@\n+x\n") == "a\nx\nb\n" && fixed("a\nb\n", "+++ m\n@@ -0,0 +1 @@\n+x\n") == "x\na\nb\n" && fixed("a", "+++ m\n@@ -9,0 +10 @@\n+x\n") == "a\nx\n");
    CHECK(fixed("a\nb\n", "+++ m\n@@ @@\n+x\n", &why) == "!" && why == "it does not say where its lines belong" && fixed("", "+++ m\n@@ @@\n+x\n") == "x\n");
    CHECK(fixed("a\nx\nb\n", "+++ m\n@@ -2 +1,0 @@\n-x\n") == "a\nb\n" && fixed("a\nb\n", "+++ m\n@@ -2 +1,0 @@\n-x\n") == "!");
    CHECK(fixed("a  \n\nb\n", "+++ m\r\n@@ -1,3 +1,3 @@\r\n a\r\n\r\n-b\r\n+c\r\n\r\nThat is all.\r\n") == "a\n\nc\n");
    CHECK(fixed("-- old\nk\n", "--- m\n+++ m\n@@ -1,2 +1,2 @@\n--- old\n+++ new\n k\n") == "++ new\nk\n");

    const auto two = fixes_in("diff --git a/x.py b/x.py\n--- a/x.py\t2026\n+++ b/x.py\t2026\n@@ -1 +1 @@\n-a\n+b\n@@ -5 +5 @@\n-c\n+d\n\\ No newline at end of file\n--- /dev/null\n+++ b/y.metal\n@@ -0,0 +1 @@\n+z\n");
    CHECK(two.size() == 2 && two[0].name == "x.py" && two[0].parts.size() == 2 && two[0].parts[1].line == 5u && two[1].name == "y.metal" && two[1].parts[0].before.empty());
    for (const char* none : {"", "no fix here", "@@", "+++ a\n", "+++ a\n@@ -1 +1 @@\n a\n b\n", "--- a\n- b\n+ c\n"}) CHECK(fixes_in(none).empty());

    // A change that is copied comes back as it was, also into a text that has more lines above by now.
    std::mt19937 random(11);
    for (int round = 0; round < 2000; ++round) {
        std::vector<std::string> a(random() % 40), b;
        for (size_t i = 0; i < a.size(); ++i) a[i] = random() % 5 ? "line " + std::to_string(i) : "";
        for (const auto& l : a) {
            if (random() % 9 == 0) b.push_back("new " + std::to_string(random()));
            if (random() % 9) b.push_back(l);
        }
        const std::string before = joined(a), now = joined(b);
        const CodeChanges c = changes_between(before, now);
        const std::string sent = as_diff("x.py", before, now, c);
        const bool good_copy = c.parts.empty() ? fixes_in(sent).empty() : fixed(before, sent) == now && fixed("0\n1\n2\n" + before, sent) == "0\n1\n2\n" + now;
        if (!good_copy) std::printf("%s", sent.c_str());
        CHECK(good_copy);
    }
}

int main() {
    fixes();
    CHECK(changes_between("a\nb\n", "a\nb\n").parts.empty() && changes_between("", "").parts.empty() && changes_between("a", "a\n").parts.empty());
    CHECK(changes_between("a\r\nb\r\n", "a\nb\n").parts.empty());
    CHECK(shown("a\nb\nc\n", "a\nB\nc\n", 1) == "=1a -2b +2B =3c ");
    CHECK(shown("a\nb\nc\n", "a\nc\n", 0) == "... -2b ... " && shown("a\nc\n", "a\nb\nc\n", 0) == "... +2b ... ");
    CHECK(shown("", "a\n", 3) == "+1a " && shown("a\n", "", 3) == "-1a ");
    const std::string nine = "1\n2\n3\n4\n5\n6\n7\n8\n9\n";
    CHECK(shown(nine, "1\nx\n3\n4\n5\n6\n7\n8\ny\n", 1) == "=11 -22 +2x =33 ... =88 -99 +9y ");
    CHECK(shown(nine, "1\nx\n3\n4\n5\n6\n7\n8\ny\n", 3) == "=11 -22 +2x =33 =44 =55 =66 =77 =88 -99 +9y ");
    CHECK(shown(nine, "1\nx\n3\n4\n5\n6\n7\n8\ny\n", 1, 4) == "=11 -22 +2x =33 ... ");
    CHECK(shown("1\n2\n3\n4\n5\n", "1\n2\n4\n5\n", 1) == "... =22 -33 =34 ... ");
    const auto counts = changes_between(nine, "0\n1\n2\n4\n5\n6\n7\nx\ny\n9\n");
    CHECK(counts.added == 3 && counts.removed == 2 && counts.parts.size() == 3);

    std::mt19937 random(7);
    for (int round = 0; round < 3000; ++round) {
        std::vector<std::string> a(random() % 12), b;
        for (auto& l : a) l = std::string(1, static_cast<char>('a' + random() % 4));
        for (const auto& l : a) {
            if (random() % 4 == 0) b.push_back(std::string(1, static_cast<char>('a' + random() % 5)));
            if (random() % 4) b.push_back(l);
        }
        const std::string before = joined(a), now = joined(b);
        const CodeChanges c = changes_between(before, now);
        const size_t same = longest_common(a, b);
        const bool good = rebuilt(before, now, c) == now && c.removed == a.size() - same && c.added == b.size() - same;
        if (!good) std::printf("  %s-> %s", before.c_str(), now.c_str());
        CHECK(good);
        shown_changes(before, now, c, random() % 4, random() % 9);
    }

    // As long as the longest text in the app, and one that has nothing to do with it.
    std::vector<std::string> many, other;
    for (int i = 0; i < 20000; ++i) many.push_back("    line " + std::to_string(i % 9000) + std::string(40, 'x')), other.push_back("other " + std::to_string(i));
    auto edited = many;
    edited.insert(edited.begin() + 15000, "new");
    edited[300] = "changed";
    edited.erase(edited.begin() + 19000, edited.begin() + 19040);
    CodeChanges c;
    const double few = seconds(joined(many), joined(edited), &c);
    CHECK(c.added == 2 && c.removed == 41 && c.parts.size() == 3 && c.parts[0].new_line == 301 && rebuilt(joined(many), joined(edited), c) == joined(edited));
    const double all = seconds(joined(many), joined(other), &c);
    CHECK(c.added == 20000 && c.removed == 20000 && c.parts.size() == 1);
    std::printf("20000 lines: %.1f ms with 3 changes, %.1f ms for another text\n", few * 1e3, all * 1e3);

    const auto longest = shown_changes("a\n", std::string(500, 'b') + "\n", changes_between("a\n", std::string(500, 'b') + "\n"), 0, 9);
    CHECK(longest.size() == 2 && longest[1].text == std::string(400, 'b') + " ...");
    std::string arabic;
    for (int i = 0; i < 300; ++i) arabic += "\xD8\xA7";
    const auto cut = shown_changes("a\n", "x" + arabic, changes_between("a\n", "x" + arabic), 0, 9);
    CHECK(cut.size() == 2 && cut[1].text.size() == 1 + 2 * 199 + 4);

    CHECK(excerpt(nine, 5, 1) == "  4  4\n> 5  5\n  6  6\n" && excerpt(nine, 1, 2) == "> 1  1\n  2  2\n  3  3\n" && excerpt(nine, 9, 1) == "  8  8\n> 9  9\n");
    CHECK(excerpt(nine, 40, 2).empty() && excerpt("", 1, 2).empty() && excerpt(nine, 0, 1) == "  1  1\n");
    std::printf("code_diff_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
