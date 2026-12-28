#include "TextDiff.hpp"
#include <algorithm>
#include <unordered_map>

namespace Editor::Vcs {
namespace {
constexpr size_t maxLines = 150000;
constexpr size_t maxBytes = 4 * 1024 * 1024;
std::string hex(unsigned value, unsigned size) {
    std::string out(size, '0');
    while (size) {
        out[--size] = "0123456789abcdef"[value & 15];
        value >>= 4;
    }
    return out;
}
} // namespace

void TextDiff::split() {
    for (int k = 0; k < 2; ++k) {
        auto text = data_[k];
        while (!text.empty()) {
            auto n = text.find('\n');
            auto len = n == text.npos ? text.size() : n + 1;
            auto item = text.substr(0, len);
            lines_[k].push_back(item);
            columns_ = std::max(columns_, int(len));
            text.remove_prefix(len);
        }
    }
}

void TextDiff::changed(int i, int a, int j, int b) {
    if (i == a && j == b) return;
    if (rows_.empty() || !rows_.back().changed) hunks_.push_back(int(rows_.size()));
    added_ += b - j;
    removed_ += a - i;
    while (i < a || j < b)
        rows_.push_back({i < a ? ++i : 0, j < b ? ++j : 0, true});
}

// Patience anchors keep distant edits apart without a quadratic table for
// the whole file. Small gaps use an exact LCS even with repeated lines.
void TextDiff::align() {
    const auto& a = lines_[0];
    const auto& b = lines_[1];
    int x = 0, y = 0, m = int(a.size()), n = int(b.size());
    auto match = [&] { rows_.push_back({++x, ++y, false}); };
    while (x < m && y < n && a[x] == b[y])
        match();
    while (m > x && n > y && a[m - 1] == b[n - 1]) {
        --m;
        --n;
    }
    struct Hit {
        int left{-1}, right{-1};
    };
    std::unordered_map<std::string_view, Hit> count;
    for (int i = x; i < m; ++i) {
        auto& h = count[a[i]].left;
        h = h == -1 ? i : -2;
    }
    for (int j = y; j < n; ++j) {
        auto& h = count[b[j]].right;
        h = h == -1 ? j : -2;
    }
    std::vector<int> tail, prev(a.size(), -1);
    auto right = [&](int i) { return count.at(a[i]).right; };
    for (int i = x; i < m; ++i) {
        auto hit = count.at(a[i]);
        if (hit.left < 0 || hit.right < 0) continue;
        auto pos = std::lower_bound(tail.begin(), tail.end(), hit.right, [&](int k, int r) { return right(k) < r; });
        if (pos != tail.begin()) prev[i] = pos[-1];
        if (pos == tail.end())
            tail.push_back(i);
        else
            *pos = i;
    }
    std::vector<int> chain;
    for (int i = tail.empty() ? -1 : tail.back(); i >= 0; i = prev[i])
        chain.push_back(i);
    unsigned budget = 2000000;
    auto gap = [&](int l, int r) {
        while (x < l && y < r && a[x] == b[y])
            match();
        int lx = l, ry = r;
        while (lx > x && ry > y && a[lx - 1] == b[ry - 1]) {
            --lx;
            --ry;
        }
        auto w = size_t(ry - y + 1), size = w * (lx - x + 1);
        if (x < lx && y < ry && size <= std::min(65536u, budget)) {
            budget -= unsigned(size);
            std::vector<unsigned short> lengths(size);
            auto u = x, v = y;
            auto at = [&](int i, int j) -> unsigned short& { return lengths[(i - u) * w + j - v]; };
            for (int i = lx; i-- > x;)
                for (int j = ry; j-- > y;)
                    at(i, j) = a[i] == b[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            while (x < lx && y < ry) {
                int i = x, j = y;
                while (i < lx && j < ry && a[i] != b[j]) {
                    if (at(i + 1, j) >= at(i, j + 1))
                        ++i;
                    else
                        ++j;
                }
                changed(x, i, y, j);
                x = i;
                y = j;
                if (x < lx && y < ry) match();
            }
        }
        changed(x, lx, y, ry);
        x = lx;
        y = ry;
        while (x < l)
            match();
    };
    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
        gap(*it, right(*it));
        match();
    }
    gap(m, n);
    while (x < int(a.size()))
        match();
}

void TextDiff::load(std::string_view a, std::string_view b) {
    *this = TextDiff{};
    data_ = {a, b};
    bytes_ = std::ranges::any_of(data_, [](auto text) {
        return text.size() > maxBytes || text.find('\0') != text.npos || std::ranges::count(text, '\n') >= maxLines;
    });
    if (bytes_) {
        constexpr size_t stride = 12;
        auto size = std::max(a.size(), b.size());
        columns_ = stride * 3;
        // Index only run boundaries. A very large file stays scrollable.
        bool last = false;
        for (size_t pos = 0; pos < size; pos += stride) {
            auto block = [&](auto text) { return text.substr(std::min(pos, text.size()), stride); };
            bool diff = block(a) != block(b);
            if (diff && !last && hunks_.size() < maxLines) hunks_.push_back(int(pos / stride));
            last = diff;
        }
    } else {
        split();
        align();
    }
    if (!hunks_.empty()) first_ = std::max(0, hunks_[0] - 4);
}

std::string TextDiff::line(int side, int index) const {
    if (!index) return {};
    if (bytes_) {
        auto bytes = data_[side];
        size_t pos = size_t(index - 1) * 12;
        if (pos >= bytes.size()) return {};
        std::string out;
        for (unsigned char c : bytes.substr(std::min(pos + column_ / 3, bytes.size()), 12 - column_ / 3))
            out += hex(c, 2) + " ";
        return out;
    }
    auto text = lines_[side][index - 1];
    bool terminated = text.ends_with('\n');
    if (terminated) text.remove_suffix(1);
    bool cr = text.ends_with('\r');
    if (cr) text.remove_suffix(1);
    text.remove_prefix(std::min(text.size(), size_t(column_)));
    while (!text.empty() && (text.front() & 0xc0) == 0x80)
        text.remove_prefix(1);
    std::string out(text.substr(0, 1600));
    std::ranges::replace(out, '\t', ' ');
    if (cr) out += " [CR]";
    if (!terminated) out += " [EOF]";
    return out;
}

void TextDiff::draw(Surface& ui, Box box) {
    if (box.w < 50 || box.h < 40) return;
    ui.fill(box, Palette::inset);
    const int x = box.x, y = box.y;
    const int visible = std::max(1, (box.h - 36) / 21);
    const int count = bytes_ ? int((std::max(data_[0].size(), data_[1].size()) + 11) / 12) : int(rows_.size());
    auto jump = [&](bool next) {
        if (hunks_.empty()) return;
        auto i = std::upper_bound(hunks_.begin(), hunks_.end(), first_ + 2);
        if (!next) i = std::lower_bound(hunks_.begin(), hunks_.end(), first_ + 2);
        first_ = std::max(
            0, (next ? (i == hunks_.end() ? hunks_.front() : *i) : (i == hunks_.begin() ? hunks_.back() : i[-1])) - 2);
    };
    if (ui.button({x + 5, y + 5, 58, 24}, "Prev", false, !hunks_.empty())) jump(false);
    if (ui.button({x + 66, y + 5, 58, 24}, "Next", false, !hunks_.empty())) jump(true);
    if (ui.button({x + 128, y + 5, 38, 24}, "<", false, column_ > 0)) column_ -= 12;
    if (ui.button({x + 169, y + 5, 38, 24}, ">", false, column_ < columns_)) column_ += 12;
    std::string stat =
        bytes_ ? "Hex   offset + bytes" : std::to_string(removed_) + " removed   " + std::to_string(added_) + " added";
    ui.text({x + 216, y + 4, box.w - 219, 25}, stat + "    " + std::to_string(hunks_.size()) + " change groups",
            Palette::heading);
    column_ = std::clamp(column_ + ui.horizontal(box) * 6, 0, columns_);
    first_ = std::clamp(first_ + ui.scroll(box) * 4, 0, std::max(0, count - visible));
    const int half = (box.w - 12) / 2;
    for (int j = 0; j < visible && first_ + j < count; ++j) {
        const int k = first_ + j, top = y + 33 + j * 21;
        Pair row = bytes_ ? Pair{k + 1, k + 1, false} : rows_[k];
        std::string lines[]{line(0, row.a), line(1, row.b)};
        if (bytes_) row.changed = lines[0] != lines[1];
        for (int side = 0; side < 2; ++side) {
            int left = x + side * half, index = side ? row.b : row.a;
            auto color = row.changed ? (side ? Palette::success : Palette::warning) : Palette::muted;
            if (row.changed) ui.fill({left, top, half - 1, 20}, Palette::panel);
            if (!index) continue;
            ui.text({left + 3, top, 70, 20},
                    bytes_ ? hex((index - 1) * 12, 8)
                           : std::to_string(index) + (row.changed ? (side ? " +" : " -") : ""),
                    color);
            ui.text({left + 78, top, half - 80, 20}, lines[side], row.changed ? color : Palette::text);
        }
    }
    ui.fill({x + half - 1, y + 32, 1, box.h - 32}, Palette::border);
    if (count > visible) {
        Box track{x + box.w - 10, y + 34, 9, box.h - 36};
        const int h = std::min(track.h, std::max(12, track.h * visible / count));
        if (ui.hover(track) && (ui.gestures.held & LeftButton))
            first_ = std::clamp(int((ui.mouse.y - track.y - h * .5f) * (count - visible) / std::max(1, track.h - h)), 0,
                                count - visible);
        ui.fill(track, Palette::panel);
        ui.fill({track.x, track.y + int(std::int64_t(first_) * (track.h - h) / (count - visible)), track.w, h},
                Palette::muted);
    }
}
} // namespace Editor::Vcs
