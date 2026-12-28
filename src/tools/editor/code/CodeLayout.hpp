#pragma once

#include "CodeDocument.hpp"

namespace Editor {
class CodeLayout {
  public:
    struct Row {
        std::size_t start, stop;
        int number, column;
        bool operator==(const Row&) const = default;
    };
  private:
    using Rows = std::vector<Row>;
    Rows rows_;
    int width_{};
    unsigned sequence_{};
    std::filesystem::path path_;

    static void wrapLine(Rows& rows, const CodeDocument& d, int n, int cols) {
        auto start = d.lineStart(n), end = d.lineEnd(n);
        int column = 0;
        do {
            auto stop = start, space = start;
            int width = 0, spaceWidth = 0;
            while (stop < end) {
                const int step = CodeLines::width(d.text[stop]);
                if (width + step > cols) break;
                width += step;
                const bool separator = d.text[stop] == ' ' || d.text[stop] == '\t';
                stop = d.next(stop);
                if (separator) { space = stop; spaceWidth = width; }
            }
            if (stop < end && space > start) { stop = space; width = spaceWidth; }
            rows.push_back({start, stop, n, column});
            column += width;
            start = stop;
        } while (start < end);
    }

    void update(const CodeDocument& d, const CodeLines::Edit& edit) {
        auto first = std::ranges::lower_bound(rows_, edit.first, {}, &Row::number);
        auto last = std::ranges::upper_bound(first, rows_.end(), edit.last, {}, &Row::number);
        if (last == rows_.end()) {
            rows_.erase(first, last);
            for (int n = edit.first; n <= edit.newLast; ++n) wrapLine(rows_, d, n, width_);
            return;
        }
        Rows changed;
        for (int n = edit.first; n <= edit.newLast; ++n) wrapLine(changed, d, n, width_);
        const auto shift = edit.newLast - edit.last;
        if (edit.delta || shift) {
            for (auto it = last; it != rows_.end(); ++it) {
                it->number += shift;
                it->start += edit.delta;
                it->stop += edit.delta;
            }
        }
        if (std::size_t(last - first) == changed.size()) std::ranges::copy(changed, first);
        else {
            auto where = rows_.erase(first, last);
            rows_.insert(where, changed.begin(), changed.end());
        }
    }

  public:
    void reset() { width_ = 0; }
    int width() const { return width_; }
    const Rows& layout(const CodeDocument& d, int cols) {
        const auto& edit = d.lastEdit();
        cols = std::max(4, cols);
        const bool same = width_ == cols && path_ == d.path;
        if (same && sequence_ == edit.sequence) return rows_;
        if (same && edit.first >= 0 && sequence_ + 1 == edit.sequence) update(d, edit);
        else {
            width_ = cols;
            path_ = d.path;
            rows_.clear();
            for (int n = 0; n < d.lineCount(); ++n) wrapLine(rows_, d, n, cols);
        }
        sequence_ = edit.sequence;
        return rows_;
    }
    void vertical(CodeDocument& d, int step, bool extend) {
        layout(d, width_);
        const auto current = std::prev(std::ranges::upper_bound(rows_, d.cursor, {}, &Row::start));
        const int next = std::clamp(int(current - rows_.begin()) + step, 0, int(rows_.size()) - 1);
        const auto& target = rows_[next];
        const int column = d.column(d.cursor) - current->column;
        auto position = d.atColumn(target.start, column);
        if (next + 1 < int(rows_.size()) && rows_[next + 1].number == target.number && position >= target.stop)
            position = d.prev(target.stop);
        d.move(std::min(position, target.stop), extend);
    }

    // Split a token at tabs even inside literals and comments. The callback receives
    // the whole token for navigation, and only the visible text for drawing.
    template<bool skipSpaces = false>
    static void visible(const CodeDocument& d, Row row, int left, int cols, auto&& draw) {
        auto pos = left ? d.atColumn(row.start, left) : row.start;
        if (pos >= row.stop) return;
        const auto end = d.lineEnd(row.number);
        if (CodeDocument::word(d.text[pos])) {
            // Recover identifiers cut by the viewport without rescanning an unbounded line.
            const auto limit = pos > 256 ? pos - 256 : 0;
            while (pos > limit && CodeDocument::word(d.text[pos - 1])) --pos;
        }
        int column = pos == row.start ? 0 : d.column(pos) - row.column;
        while (pos < row.stop && column < left + cols) {
            if constexpr (skipSpaces) {
                if (d.text[pos] == ' ' || d.text[pos] == '\t') {
                    column += CodeLines::width(d.text[pos++]);
                    continue;
                }
            }
            const auto token = pos;
            const auto color = d.token(pos, end);
            const auto stop = std::min(pos, row.stop);
            auto at = token;
            while (at < stop && column < left + cols) {
                if (column < left || d.text[at] == '\t') {
                    column += CodeLines::width(d.text[at]);
                    at = d.next(at);
                    continue;
                }
                const auto from = at;
                const int x = column;
                while (at < stop && column < left + cols && d.text[at] != '\t') {
                    column += CodeLines::width(d.text[at]);
                    at = d.next(at);
                }
                draw(token, pos, std::string_view(d.text).substr(from, at - from), x - left, column - x, color);
            }
        }
    }
    // Hit testing uses the original tokens. Only contiguous, equally styled glyphs
    // share a label, and gaps (including expanded tabs) keep their visual columns.
    static void paint(const CodeDocument& d, Row row, int left, int cols, auto&& inspect, auto&& draw) {
        std::string_view run;
        int x{};
        unsigned ink{};
        auto flush = [&] { if (!run.empty()) draw(x, run, ink); };
        visible<true>(d, row, left, cols,
            [&](auto token, auto end, std::string_view text, int col, int width, unsigned color) {
                if (text == " ") return;
                inspect(token, end, col, width, color);
                if (!run.empty() && ink == color && run.data() + run.size() == text.data()) {
                    run = std::string_view(run.data(), run.size() + text.size());
                    return;
                }
                flush();
                x = col;
                run = text;
                ink = color;
            });
        flush();
    }
};
}
