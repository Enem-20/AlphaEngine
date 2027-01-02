#include "TextDiff.hpp"
#include "DiffViewStyle.hpp"
#include <Alpha/Json/Utf8.hpp>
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

void TextDiff::split(bool measure) {
    for (int k = 0; k < 2; ++k) {
        auto text = data_[k];
        while (!text.empty()) {
            auto n = text.find('\n');
            auto len = n == text.npos ? text.size() : n + 1;
            auto item = text.substr(0, len);
            lines_[k].push_back(item);
            text.remove_prefix(len);
            if (!measure) continue;
            diff_fields::Line line(item);
            int col = 0;
            for (size_t i = 0, checkpoint = 512; i < line.text.size(); ++i) {
                const int width = CodeLines::width(line.text[i]);
                if (i >= checkpoint && width) {
                    offsets_[k].push_back({int(lines_[k].size()), col, int(i)});
                    checkpoint = i + 512;
                }
                col += width;
            }
            columns_ = std::max(columns_, col + int(line.suffix.size()));
        }
    }
}

void TextDiff::changed(int i, int a, int j, int b) {
    if (i == a && j == b) return;
    if (rows_.empty() || !rows_.back().changed) hunks_.push_back(int(rows_.size()));
    added_ += b - j;
    removed_ += a - i;
    while (i < a || j < b)
        rows_.push_back({.a = i < a ? ++i : 0, .b = j < b ? ++j : 0, .changed = true});
}

// Patience anchors keep distant edits apart without a quadratic table for
// the whole file. Small gaps use an exact LCS even with repeated lines.
void TextDiff::align() {
    const auto& a = lines_[0];
    const auto& b = lines_[1];
    rows_.reserve(std::max(a.size(), b.size()));
    int x = 0, y = 0, m = int(a.size()), n = int(b.size());
    auto match = [&] { rows_.push_back({++x, ++y}); };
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
        const auto w = size_t(ry - y + 1), h = size_t(lx - x + 1);
        if (x < lx && y < ry && h <= std::min(65536u, budget) / w) {
            const auto size = w * h;
            budget -= unsigned(size);
            std::vector<unsigned short> lengths(size);
            auto u = x, v = y;
            auto at = [&](int i, int j) -> unsigned short& { return lengths[(i - u) * w + j - v]; };
            for (int i = lx; i-- > x;)
                for (int j = ry; j-- > y;)
                    at(i, j) = a[i] == b[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            // Flush a replacement only at a match or at the end of the
            // entire gap. Stopping at the first exhausted side split a
            // one-line edit into unrelated deletion and insertion rows.
            int i = x, j = y;
            while (i < lx && j < ry) {
                if (a[i] == b[j]) {
                    changed(x, i, y, j);
                    x = i++;
                    y = j++;
                    match();
                } else if (at(i + 1, j) >= at(i, j + 1)) ++i;
                else ++j;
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

bool TextDiff::mergeable(std::string_view bytes) {
    if (bytes.size()>maxBytes) return false;
    std::size_t lines{};
    for (std::size_t i=0; i<bytes.size();) {
        const unsigned char c=bytes[i];
        if (c>=128) {
            if (!Alpha::Json::consumeUtf8(bytes,i)) return false;
        } else {
            if (c=='\n' && ++lines >= maxLines) return false;
            if ((c<32 && c!='\t' && c!='\r' && c!='\n') || c==127) return false;
            ++i;
        }
    }
    return true;
}

std::vector<TextDiff::Edit> TextDiff::edits(std::string_view ancestor, std::string_view revision) {
    if (ancestor==revision) return {};
    TextDiff diff;
    diff.data_={ancestor,revision};
    diff.split(false);
    diff.align();
    std::vector<Edit> result;
    result.reserve(diff.hunks_.size());
    std::size_t a{}, b{};
    unsigned line=1;
    auto advance=[&](const Pair& row) {
        if (row.a) {
            a+=diff.lines_[0][row.a-1].size();
            ++line;
        }
        if (row.b) b+=diff.lines_[1][row.b-1].size();
    };
    for (std::size_t i=0; i<diff.rows_.size();) {
        if (!diff.rows_[i].changed) { advance(diff.rows_[i++]); continue; }
        const auto start=a, offset=b;
        const auto first=line;
        while (i<diff.rows_.size() && diff.rows_[i].changed) advance(diff.rows_[i++]);
        result.push_back({start,a,first,revision.substr(offset,b-offset)});
    }
    return result;
}

void TextDiff::load(std::string_view a, std::string_view b) {
    *this = TextDiff{};
    data_ = {a, b};
    std::array<size_t, 2> counts{};
    for (int side = 0; side < 2; ++side) {
        auto text = data_[side];
        if (text.size() > maxBytes || text.find('\0') != text.npos ||
            (counts[side] = std::ranges::count(text, '\n')) >= maxLines) {
            bytes_ = true;
            break;
        }
    }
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
        for (int side = 0; side < 2; ++side) lines_[side].reserve(counts[side] + 1);
        split();
        align();
        highlight();
    }
    if (!hunks_.empty()) {
        active_ = 0;
        first_ = std::max(0, hunks_[0] - 4);
        if (auto fields = changes(hunks_[0]); !fields.empty())
            column_ = std::max(0, std::min(fields[0][0].begin, fields[0][1].begin) - 16);
    }
}

void TextDiff::highlight() {
    // Align on the worker once. Bound both matrix work for the entire file
    // and UI elements per row for dense generated data.
    unsigned budget = 4000000;
    for (auto& row : rows_) {
        if (!row.changed || !row.a || !row.b) continue;
        row.offset = unsigned(marks_.size());
        diff_fields::mark(lines_[0][row.a - 1], lines_[1][row.b - 1], budget, [&](auto span) {
            if (row.fields >= 8) {
                for (int s = 0; s < 2; ++s) marks_.back()[s].end = span[s].end;
                return;
            }
            marks_.push_back(span);
            ++row.fields;
        });
    }
}

std::string TextDiff::line(int side, int index, int width) const {
    if (!index || width <= 0) return {};
    std::string out;
    if (bytes_) {
        auto bytes = data_[side];
        size_t pos = size_t(index - 1) * 12;
        for (unsigned char c : bytes.substr(std::min(pos, bytes.size()), 12))
            out += hex(c, 2) + " ";
        return out.substr(std::min(size_t(column_), out.size()), width);
    }
    diff_fields::Line line(lines_[side][index - 1]);
    auto text = line.text;
    int column = 0;
    if (column_ >= 512) {
        const auto& table = offsets_[side];
        auto it = std::ranges::upper_bound(table, std::pair{index, column_}, {}, [](Checkpoint entry) {
            return std::pair{entry.row, entry.column};
        });
        if (it != table.begin() && it[-1].row == index) {
            column = it[-1].column;
            text.remove_prefix(it[-1].byte);
        }
    }
    const int end = column_ + width;
    auto append = [&](std::string_view source) {
        for (char c : source) {
            const auto step = CodeLines::width(c);
            if (column >= end && step) break;
            if (c == '\t') {
                int count = std::min(column + step, end) - std::max(column, column_);
                if (count > 0) out.append(count, ' ');
            } else if (column >= column_ && (step || column > column_))
                out.push_back(c);
            column += step;
        }
    };
    append(text);
    if (column < end) append(line.suffix);
    return out;
}

void TextDiff::draw(Surface& ui, Box box) {
    if (box.w < 220 || box.h < 80) return;
    ui.fill(box, Palette::inset);
    const int x = box.x, y = box.y, half = (box.w - 12) / 2;
    const int visible = std::max(1, (box.h - 59) / 21);
    const int count = bytes_ ? int((std::max(data_[0].size(), data_[1].size()) + 11) / 12) : int(rows_.size());
    constexpr int cell = 9;
    const int gutter = bytes_ ? 89 : half >= 195 ? 76 : 38;
    const int width = (half - gutter - 4) / cell;
    auto jump = [&](int step) {
        if (hunks_.empty()) return;
        const int size = int(hunks_.size());
        if (active_ < 0) {
            auto it = std::lower_bound(hunks_.begin(), hunks_.end(), first_);
            active_ = int(it - hunks_.begin()) - (step > 0);
        }
        active_ = (active_ + step + size) % size;
        const int row = hunks_[active_];
        first_ = std::max(0, row - 2);
        auto fields = changes(row);
        column_ = fields.empty() ? 0 : std::max(0, std::min(fields[0][0].begin, fields[0][1].begin) - width / 4);
    };
    if (ui.button({x + 5, y + 4, 58, 23}, "Prev", false, !hunks_.empty())) jump(-1);
    if (ui.button({x + 66, y + 4, 58, 23}, "Next", false, !hunks_.empty())) jump(1);
    const int limit = std::max(0, columns_ - width);
    if (ui.button({x + 128, y + 4, 38, 23}, "<", false, column_ > 0)) column_ -= 12;
    if (ui.button({x + 169, y + 4, 38, 23}, ">", false, column_ < limit)) column_ += 12;
    auto label = (active_ >= 0 ? std::to_string(active_ + 1) + " / " : "") + std::to_string(hunks_.size()) +
                 (bytes_ ? " change groups    Hex offset + bytes" : " change groups    Highlighted fields differ");
    ui.text({x + 216, y + 3, box.w - 219, 25}, label, Palette::heading);
    column_ = std::clamp(column_ + ui.horizontal(box) * 6, 0, limit);
    if (auto wheel = ui.scroll(box)) {
        first_ += wheel * 4;
        active_ = -1;
    }
    first_ = std::clamp(first_, 0, std::max(0, count - visible));
    for (int side = 0; side < 2; ++side) {
        auto title = std::string(side ? "B   + Added" : "A   - Removed");
        if (!bytes_) title += "    " + std::to_string(side ? added_ : removed_);
        diff_style::heading(ui, {x + side * half, y + 31, half - 1, 25}, side, title);
    }
    const auto inset = ui.color(Palette::inset);
    for (int j = 0; j < visible && first_ + j < count; ++j) {
        const int k = first_ + j, top = y + 57 + j * 21;
        Pair row{};
        std::string_view block[2];
        if (bytes_) {
            const auto pos = size_t(k) * 12;
            for (int s = 0; s < 2; ++s) block[s] = data_[s].substr(std::min(pos, data_[s].size()), 12);
            row.a = block[0].empty() ? 0 : k + 1;
            row.b = block[1].empty() ? 0 : k + 1;
            row.changed = block[0] != block[1];
        } else row = rows_[k];
        for (int side = 0; side < 2; ++side) {
            const int left = x + side * half, index = side ? row.b : row.a;
            if (!index) {
                ui.fill({left, top, half - 1, 20}, Palette::panel);
                continue;
            }
            const unsigned ink = ui.color(diff_style::ink(side));
            if (row.changed) {
                ui.rawFill({left, top, half - 1, 20}, diff_style::mix(inset, ink, row.a && row.b ? 30 : 58));
                ui.rawFill({left, top, 4, 20}, ink);
                auto highlight = [&](diff_fields::Range range) {
                    int l = range.begin - column_, r = range.end - column_;
                    if (l == r && l >= 0 && l < width) {
                        ui.rawFill({left + gutter + l * cell, top + 2, 2, 16}, ink);
                        return;
                    }
                    l = std::max(0, l);
                    r = std::min(width, r);
                    if (r > l)
                        ui.rawFill({left + gutter + l * cell, top, (r - l) * cell, 20}, diff_style::mix(inset, ink, 100));
                };
                if (bytes_) {
                    for (int i = 0; i < int(block[side].size()); ++i)
                        if (i >= int(block[!side].size()) || block[side][i] != block[!side][i])
                            highlight({i * 3, i * 3 + 2});
                } else {
                    for (const auto& field : changes(k)) highlight(field[side]);
                }
            }
            auto number = bytes_ ? hex((index - 1) * 12, 8) : std::to_string(index);
            if (row.changed && !bytes_) number.insert(0, side ? "+ " : "- ");
            ui.text({left + 7, top, gutter - 9, 20}, number, row.changed ? ink : Palette::muted);
            ui.text({left + gutter, top, half - gutter - 3, 20}, line(side, index, width), Palette::text, false, true);
        }
    }
    ui.fill({x + half - 1, y + 31, 1, box.h - 31}, Palette::divider);
    if (count > visible) {
        Box track{x + box.w - 10, y + 57, 9, box.h - 59};
        const int h = std::min(track.h, std::max(12, track.h * visible / count));
        if (ui.hover(track) && (ui.gestures.held & LeftButton)) {
            first_ = std::clamp(int((ui.mouse.y - track.y - h * .5f) * (count - visible) / std::max(1, track.h - h)), 0,
                                count - visible);
            active_ = -1;
        }
        ui.fill(track, Palette::panel);
        ui.fill({track.x, track.y + int(std::int64_t(first_) * (track.h - h) / (count - visible)), track.w, h},
                Palette::muted);
    }
}
} // namespace Editor::Vcs
