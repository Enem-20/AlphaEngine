#pragma once

#include "CodeLines.hpp"
#include <algorithm>
#include <array>
#include <string_view>

namespace Editor::Vcs::diff_fields {
struct Range {
    int begin{}, end{};
    bool operator==(const Range&) const = default;
};
using Change = std::array<Range, 2>;

// Byte offsets are never used as x positions. The editor font advances one
// cell per code point and four per tab, including in leading indentation.
inline int columns(std::string_view s) {
    int n = 0;
    for (char c : s) n += CodeLines::width(c);
    return n;
}
struct Line {
    std::string_view text, suffix;
    explicit Line(std::string_view row) : text(row) {
        const bool lf = text.ends_with('\n');
        if (lf) text.remove_suffix(1);
        const bool cr = text.ends_with('\r');
        if (cr) text.remove_suffix(1);
        suffix = cr ? (lf ? " [CR]" : " [CR] [EOF]") : (lf ? "" : " [EOF]");
    }
};

// Limit the cost of unrelated lines, e.g. minified data. Even when the
// alignment budget runs out, keep the matching prefix and suffix unmarked.
inline Change middle(std::string_view a, std::string_view b) {
    const auto n = std::min(a.size(), b.size());
    size_t x = 0, y = 0;
    while (x < n && a[x] == b[x]) ++x;
    while (x && ((x < a.size() && !CodeLines::width(a[x])) || (x < b.size() && !CodeLines::width(b[x])))) --x;
    while (x + y < n && a[a.size() - y - 1] == b[b.size() - y - 1]) ++y;
    while (y && !CodeLines::width(a[a.size() - y])) --y;
    const int start = columns(a.substr(0, x));
    auto part = [&](auto text) { return Range{start, start + columns(text.substr(x, text.size() - x - y))}; };
    return {part(a), part(b)};
}

// Keep identifiers, numbers and whitespace whole. Punctuation anchors edits
// in structured rows such as JSON properties or argument lists.
struct Tokens {
    static constexpr int limit = 128;
    std::array<std::string_view, limit> items;
    std::array<int, limit + 1> positions;
    int count{};
    static int kind(unsigned char c) {
        if (c == ' ' || c == '\t') return 1;
        if (c >= '0' && c <= '9') return 2;
        if (c >= 128 || c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return 3;
        return 0;
    }
    bool split(std::string_view s) {
        positions[0] = 0;
        while (!s.empty()) {
            if (count == limit) return false;
            const int type = kind(s.front());
            size_t n = 1;
            if (type) {
                while (n < s.size()) {
                    const int next = kind(s[n]);
                    if (next != type && !(type == 3 && next == 2) &&
                        !(type == 2 && s[n] == '.' && n + 1 < s.size() && kind(s[n + 1]) == 2)) break;
                    ++n;
                }
            }
            items[count] = s.substr(0, n);
            positions[count + 1] = positions[count] + columns(items[count]);
            ++count;
            s.remove_prefix(n);
        }
        return true;
    }
};

inline void mark(std::string_view before, std::string_view after, unsigned& budget, auto emit) {
    Line a(before), b(after);
    if (a.text != b.text) {
        Tokens left, right;
        if (!budget || std::max(a.text.size(), b.text.size()) > 4096 || !left.split(a.text) || !right.split(b.text) ||
            unsigned((left.count + 1) * (right.count + 1)) > budget) {
            emit(middle(a.text, b.text));
        } else {
            const int n = left.count, m = right.count;
            budget -= unsigned((n + 1) * (m + 1));
            unsigned char lens[Tokens::limit + 1][Tokens::limit + 1];
            for (int j = 0; j <= m; ++j) lens[n][j] = 0;
            for (int i = n; i-- > 0;) {
                lens[i][m] = 0;
                for (int j = m; j-- > 0;)
                    lens[i][j] = left.items[i] == right.items[j] ? 1 + lens[i + 1][j + 1]
                                                                : std::max(lens[i + 1][j], lens[i][j + 1]);
            }
            for (int x = 0, y = 0; x < n || y < m;) {
                const int l = x, r = y;
                while ((x < n || y < m) && (x == n || y == m || left.items[x] != right.items[y])) {
                    if (y == m || (x < n && lens[x + 1][y] >= lens[x][y + 1])) ++x;
                    else ++y;
                }
                if (x != l || y != r)
                    emit(Change{Range{left.positions[l], left.positions[x]}, Range{right.positions[r], right.positions[y]}});
                if (x < n && y < m) { ++x; ++y; }
            }
        }
    }
    if (a.suffix != b.suffix) {
        auto ending = [](Line s) {
            const int start = columns(s.text);
            return Range{start, start + int(s.suffix.size())};
        };
        emit(Change{ending(a), ending(b)});
    }
}
} // namespace Editor::Vcs::diff_fields
