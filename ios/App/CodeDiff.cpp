#include "CodeDiff.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <unordered_map>

namespace via::app {
namespace {

constexpr size_t kLongestShown = 400;    // characters of a line; the longest in the app's code has 14,000
constexpr ptrdiff_t kMostSteps = 1500;   // beyond that many differences, a text counts as another one

// Without the newline. A last line without one is a line; a text that ends with one has no empty line behind it.
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> out;
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        std::string_view line = text.substr(0, end);
        if (line.ends_with('\r')) line.remove_suffix(1);
        out.push_back(line);
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

using Numbers = std::vector<uint32_t>;  // of the lines: equal lines have the same one

// Myers' shortest way from a to b. Marks the lines of each that the other does not have. False: too many differences.
bool compare(const Numbers& a, size_t a0, size_t a1, const Numbers& b, size_t b0, size_t b1, std::vector<bool>& gone, std::vector<bool>& fresh) {
    const ptrdiff_t n = static_cast<ptrdiff_t>(a1 - a0), m = static_cast<ptrdiff_t>(b1 - b0), most = std::min(n + m, kMostSteps);
    std::vector<ptrdiff_t> far(static_cast<size_t>(2 * most + 3));  // the furthest line of a on each diagonal
    std::vector<std::vector<ptrdiff_t>> steps;
    const auto on = [&](std::vector<ptrdiff_t>& v, ptrdiff_t diagonal, ptrdiff_t of) -> ptrdiff_t& { return v[static_cast<size_t>(diagonal + of + 1)]; };
    for (ptrdiff_t d = 0; d <= most; ++d) {
        for (ptrdiff_t k = -d; k <= d; k += 2) {
            ptrdiff_t x = d == 0 ? 0 : k == -d || (k != d && on(far, k - 1, most) < on(far, k + 1, most)) ? on(far, k + 1, most) : on(far, k - 1, most) + 1;
            while (x < n && x - k < m && x - k >= 0 && a[a0 + static_cast<size_t>(x)] == b[b0 + static_cast<size_t>(x - k)]) ++x;
            on(far, k, most) = x;
            if (x < n || x - k < m) continue;
            // Back through the steps.
            ptrdiff_t at = x, diagonal = k;
            for (ptrdiff_t s = d; s > 0; --s) {
                std::vector<ptrdiff_t>& before = steps[static_cast<size_t>(s - 1)];
                const auto had = [&](ptrdiff_t j) { return j < -(s - 1) || j > s - 1 ? -1 : on(before, j, s - 1); };
                const bool put_in = diagonal == -s || (diagonal != s && had(diagonal - 1) < had(diagonal + 1));
                const ptrdiff_t from = put_in ? diagonal + 1 : diagonal - 1;
                at = had(from);
                if (put_in) fresh[b0 + static_cast<size_t>(at - from)] = true;
                else gone[a0 + static_cast<size_t>(at)] = true;
                diagonal = from;
            }
            return true;
        }
        std::vector<ptrdiff_t> kept(static_cast<size_t>(2 * d + 3));
        for (ptrdiff_t k = -d; k <= d; ++k) on(kept, k, d) = on(far, k, most);
        steps.push_back(std::move(kept));
    }
    return false;
}

// Of a line that was sent around: programs drop and add spaces at its end.
std::string_view without_end_spaces(std::string_view line) { return line.substr(0, line.find_last_not_of(" \t\r") + 1); }

// Whether `lines` has `part` from line `at` on, which counts from 0.
bool stands_at(const std::vector<std::string_view>& lines, const std::vector<std::string>& part, size_t at) {
    if (at + part.size() > lines.size()) return false;
    for (size_t i = 0; i < part.size(); ++i)
        if (without_end_spaces(lines[at + i]) != without_end_spaces(part[i])) return false;
    return true;
}

std::string shown(std::string_view line) {
    if (line.size() <= kLongestShown) return std::string(line);
    size_t end = kLongestShown;
    while (end && (line[end] & 0xC0) == 0x80) --end;  // not in the middle of a character
    return std::string(line.substr(0, end)) + " ...";
}

}  // namespace

CodeChanges changes_between(std::string_view before, std::string_view now) {
    const std::vector<std::string_view> old_lines = lines_of(before), new_lines = lines_of(now);
    std::unordered_map<std::string_view, uint32_t> known;
    const auto numbers = [&](const std::vector<std::string_view>& lines) {
        Numbers out;
        for (std::string_view line : lines) out.push_back(known.try_emplace(line, static_cast<uint32_t>(known.size())).first->second);
        return out;
    };
    const Numbers a = numbers(old_lines), b = numbers(new_lines);
    size_t start = 0, a1 = a.size(), b1 = b.size();
    while (start < a1 && start < b1 && a[start] == b[start]) ++start;
    while (a1 > start && b1 > start && a[a1 - 1] == b[b1 - 1]) --a1, --b1;
    std::vector<bool> gone(a.size()), fresh(b.size());
    if (!compare(a, start, a1, b, start, b1, gone, fresh)) {
        std::fill(gone.begin() + static_cast<ptrdiff_t>(start), gone.begin() + static_cast<ptrdiff_t>(a1), true);
        std::fill(fresh.begin() + static_cast<ptrdiff_t>(start), fresh.begin() + static_cast<ptrdiff_t>(b1), true);
    }
    CodeChanges out;
    for (size_t i = 0, j = 0; i < a.size() || j < b.size();) {
        if ((i == a.size() || !gone[i]) && (j == b.size() || !fresh[j])) {
            ++i, ++j;
            continue;
        }
        CodeChange c{i + 1, 0, j + 1, 0};
        while (i < a.size() && gone[i]) ++i, ++c.old_count;
        while (j < b.size() && fresh[j]) ++j, ++c.new_count;
        out.removed += c.old_count;
        out.added += c.new_count;
        out.parts.push_back(c);
    }
    return out;
}

std::vector<ShownLine> shown_changes(std::string_view before, std::string_view now, const CodeChanges& changes, size_t around, size_t limit) {
    using Kind = ShownLine::Kind;
    const std::vector<std::string_view> old_lines = lines_of(before), new_lines = lines_of(now);
    std::vector<ShownLine> out;
    size_t next = 1;  // the line of the changed text that is shown next
    const auto same = [&](size_t to) {
        for (; next < to; ++next) out.push_back({Kind::Same, next, shown(new_lines[next - 1])});
    };
    for (size_t i = 0; i < changes.parts.size(); ++i) {
        const CodeChange& c = changes.parts[i];
        const size_t from = c.new_line > around ? c.new_line - around : 1;
        if (from > next) out.push_back({Kind::Gap, 0, ""}), next = from;
        same(c.new_line);
        for (size_t n = 0; n < c.old_count; ++n) out.push_back({Kind::Removed, c.old_line + n, shown(old_lines[c.old_line + n - 1])});
        for (; next < c.new_line + c.new_count; ++next) out.push_back({Kind::Added, next, shown(new_lines[next - 1])});
        const size_t end = i + 1 < changes.parts.size() ? changes.parts[i + 1].new_line : new_lines.size() + 1;
        same(std::min(next + around, end));
        if (out.size() > limit) {
            out.resize(limit);
            out.push_back({Kind::Gap, 0, ""});
            return out;
        }
    }
    if (next <= new_lines.size() && !out.empty()) out.push_back({Kind::Gap, 0, ""});
    return out;
}

std::string excerpt(std::string_view text, size_t line, size_t around) {
    const std::vector<std::string_view> lines = lines_of(text);
    std::string out;
    for (size_t n = line > around ? line - around : 1; n <= std::min(line + around, lines.size()); ++n)
        out += (n == line ? "> " : "  ") + std::to_string(n) + "  " + shown(lines[n - 1]) + "\n";
    return out;
}

std::string as_diff(std::string_view name, std::string_view before, std::string_view now, const CodeChanges& changes) {
    constexpr size_t kAround = 3;
    const std::vector<std::string_view> old_lines = lines_of(before), new_lines = lines_of(now);
    std::string out = "--- " + std::string(name) + "\n+++ " + std::string(name) + "\n";
    const auto lines = [&](char sign, const std::vector<std::string_view>& of, size_t from, size_t to) {
        for (size_t n = from; n < to; ++n) (out += sign).append(of[n - 1]) += '\n';
    };
    for (size_t i = 0; i < changes.parts.size();) {
        size_t last = i;  // of the changes that share their surroundings
        while (last + 1 < changes.parts.size() && changes.parts[last + 1].old_line <= changes.parts[last].old_line + changes.parts[last].old_count + 2 * kAround) ++last;
        const CodeChange &a = changes.parts[i], &z = changes.parts[last];
        const size_t lead = std::min(kAround, a.old_line - 1), tail = std::min(kAround, old_lines.size() + 1 - (z.old_line + z.old_count));
        const size_t old_from = a.old_line - lead, new_from = a.new_line - lead;
        const size_t old_count = z.old_line + z.old_count + tail - old_from, new_count = z.new_line + z.new_count + tail - new_from;
        out += "@@ -" + std::to_string(old_count ? old_from : old_from - 1) + "," + std::to_string(old_count) + " +" +
               std::to_string(new_count ? new_from : new_from - 1) + "," + std::to_string(new_count) + " @@\n";
        size_t at = old_from;
        for (; i <= last; ++i) {
            const CodeChange& c = changes.parts[i];
            lines(' ', old_lines, at, c.old_line);
            lines('-', old_lines, c.old_line, at = c.old_line + c.old_count);
            lines('+', new_lines, c.new_line, c.new_line + c.new_count);
        }
        lines(' ', old_lines, at, at + tail);
    }
    return out;
}

std::vector<CodeFix> fixes_in(std::string_view message) {
    std::vector<CodeFix> out;
    CodeFix::Part* part = nullptr;
    size_t empty = 0;  // lines at the part's end that have not even the space of a line that stays: they may belong to the message
    const auto close = [&] {
        if (part && (part->before.size() < empty || part->now.size() < empty)) empty = 0;
        if (part) part->before.resize(part->before.size() - empty), part->now.resize(part->now.size() - empty);
        part = nullptr;
        empty = 0;
    };
    const std::vector<std::string_view> lines = lines_of(message);
    const auto names = [&](size_t i) { return i + 1 < lines.size() && lines[i].starts_with("+++ ") && lines[i + 1].starts_with("@@"); };
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view line = lines[i];
        if (line.starts_with("--- ") && names(i + 1)) {
            close();
        } else if (names(i)) {
            close();
            std::string_view name = without_end_spaces(line.substr(4, line.find('\t') - 4));
            if (name.starts_with("a/") || name.starts_with("b/")) name.remove_prefix(2);  // git's
            out.push_back({std::string(name), {}});
        } else if (line.starts_with("@@")) {
            close();
            if (out.empty()) out.emplace_back();
            part = &out.back().parts.emplace_back();
            size_t number = 0;
            if (const size_t at = line.find('-'); at != std::string_view::npos && std::from_chars(line.data() + at + 1, line.data() + line.size(), number).ec == std::errc()) part->line = number;
        } else if (part && line.empty()) {
            part->before.emplace_back(), part->now.emplace_back();
            ++empty;
        } else if (part && (line[0] == ' ' || line[0] == '-' || line[0] == '+')) {
            if (line[0] != '+') part->before.emplace_back(line.substr(1));
            if (line[0] != '-') part->now.emplace_back(line.substr(1));
            empty = 0;
        } else if (!line.starts_with('\\')) {  // "\ No newline at end of file"
            close();
        }
    }
    close();
    std::erase_if(out, [](CodeFix& f) {
        std::erase_if(f.parts, [](const CodeFix::Part& p) { return p.before == p.now; });
        return f.parts.empty();
    });
    return out;
}

bool apply_fix(std::string_view text, const CodeFix& fix, std::string* out, std::string* error) {
    std::string now(text);
    ptrdiff_t moved = 0;  // by the parts before
    for (const CodeFix::Part& p : fix.parts) {
        const std::vector<std::string_view> lines = lines_of(now);
        const auto places = [&](const std::vector<std::string>& part) {
            std::vector<size_t> found;
            for (size_t at = 0; !part.empty() && at + part.size() <= lines.size(); ++at)
                if (stands_at(lines, part, at)) found.push_back(at);
            return found;
        };
        const std::vector<size_t> done = places(p.now);  // where the text has this part already
        std::vector<size_t> open = places(p.before);
        std::erase_if(open, [&](size_t at) {
            return std::any_of(done.begin(), done.end(), [&](size_t d) { return at >= d && at + p.before.size() <= d + p.now.size(); });
        });
        const ptrdiff_t expected = static_cast<ptrdiff_t>(p.line.value_or(0)) - 1 + moved;
        const auto away = [&](size_t at) { return std::abs(static_cast<ptrdiff_t>(at) - expected); };
        const auto nearest = [&](const std::vector<size_t>& of) { return *std::min_element(of.begin(), of.end(), [&](size_t a, size_t b) { return away(a) < away(b); }); };
        moved += static_cast<ptrdiff_t>(p.now.size()) - static_cast<ptrdiff_t>(p.before.size());
        if (open.empty() && !done.empty()) continue;
        if (p.line && !open.empty() && !done.empty() && away(nearest(done)) < away(nearest(open))) continue;
        if (p.before.empty() && (p.line || lines.empty()))  // "-12,0": behind line 12
            open = {static_cast<size_t>(std::clamp<ptrdiff_t>(expected + 1, 0, static_cast<ptrdiff_t>(lines.size())))};
        if (open.empty() || (open.size() > 1 && !p.line)) {
            const auto gone = std::find_if(p.before.begin(), p.before.end(), [&](const std::string& want) { return places({want}).empty(); });
            *error = !open.empty() ? "its lines stand in " + std::to_string(open.size()) + " places and it does not say which"
                     : p.before.empty() ? "it does not say where its lines belong"
                     : gone == p.before.end() ? "the text has its lines, but not together"
                                              : "the text has no line \"" + shown(std::string_view(*gone).substr(std::min(gone->find_first_not_of(" \t"), gone->size()))) + "\"";
            return false;
        }
        const size_t at = p.line ? nearest(open) : open.front();
        const auto offset = [&](size_t line) { return line < lines.size() ? static_cast<size_t>(lines[line].data() - now.data()) : now.size(); };
        const size_t from = offset(at), to = offset(at + p.before.size());
        std::string put = from == now.size() && !now.empty() && now.back() != '\n' ? "\n" : "";
        for (const std::string& line : p.now) put += line + "\n";
        now.replace(from, to - from, put);
    }
    *out = std::move(now);
    return true;
}

}  // namespace via::app
