#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {

// Byte offsets into UTF-8 text, visual columns for the editor's fixed-width font.
class CodeLines {
    struct Line {
        std::size_t start{};
        int columns{}, special{};
        void count(char c, int sign = 1) {
            const int step = width(c);
            columns += sign * step;
            if (step != 1) special += sign;
        }
    };
    std::vector<Line> lines_;
    std::size_t bytes_{};
    int widest_{};
    bool recompute_{};

    void scan(std::string_view source, int first, std::size_t start, std::size_t end) {
        auto n = first;
        lines_[n] = {start};
        for (auto at = start; at < end; ++at) {
            if (source[at] == '\n') {
                widest_ = std::max(widest_, lines_[n].columns);
                lines_[++n] = {at + 1};
            } else lines_[n].count(source[at]);
        }
        widest_ = std::max(widest_, lines_[n].columns);
    }

  public:
    struct Edit {
        unsigned sequence{};
        int first{-1}, last{}, newLast{};
        std::ptrdiff_t delta{};
        std::size_t pos{}, removed{};
    };
  private:
    Edit edit_;
  public:
    static constexpr int width(char c) {
        return c == '\t' ? 4 : (static_cast<unsigned char>(c) & 192) == 128 ? 0 : 1;
    }
    void reset() {
        lines_.clear();
        edit_ = {edit_.sequence + 1};
    }
    const Edit& edit() const { return edit_; }
    CodeLines& ensure(std::string_view source) {
        if (!lines_.empty() && bytes_ == source.size()) return *this;
        reset();
        bytes_ = source.size();
        recompute_ = false;
        widest_ = 0;
        lines_.resize(1 + std::ranges::count(source, '\n'));
        scan(source, 0, 0, bytes_);
        return *this;
    }
    int size() const { return int(lines_.size()); }
    int widest() {
        if (recompute_) {
            widest_ = std::ranges::max_element(lines_, {}, &Line::columns)->columns;
            recompute_ = false;
        }
        return widest_;
    }
    int row(std::size_t at) const {
        return int(std::ranges::upper_bound(lines_, at, {}, &Line::start) - lines_.begin()) - 1;
    }
    std::size_t start(int n) const { return lines_[std::clamp(n, 0, size() - 1)].start; }
    std::size_t end(int n) const { return n + 1 == size() ? bytes_ : lines_[n + 1].start - 1; }
    int column(std::string_view source, std::size_t at) const {
        const auto n = row(at);
        const auto& line = lines_[n];
        if (!line.special) return int(at - line.start);
        if (at == end(n)) return line.columns;
        int result{};
        for (auto i = line.start; i < at; ++i) result += width(source[i]);
        return result;
    }
    std::size_t atColumn(std::string_view source, std::size_t from, int column) const {
        if (column <= 0) return from;
        const auto n = row(from);
        auto stop = end(n);
        if (!lines_[n].special) return std::min(stop, from + column);
        while (from < stop && column > 0) column -= width(source[from++]);
        while (from < stop && !width(source[from])) ++from;
        return from;
    }

    void replace(std::string& text, std::size_t at, std::size_t count, std::string_view value) {
        if (lines_.empty() || bytes_ != text.size()) {
            reset();
            text.replace(at, count, value);
            return;
        }
        const int first = row(at), last = row(at + count);
        const int next = first + int(std::ranges::count(value, '\n'));
        const auto delta = std::ptrdiff_t(value.size()) - std::ptrdiff_t(count);
        edit_ = {edit_.sequence + 1, first, last, next, delta, at, count};
        if (first == last && first == next) {
            auto& line = lines_[first];
            auto old = line.columns;
            for (char c : std::string_view(text).substr(at, count)) line.count(c, -1);
            for (char c : value) line.count(c);
            if (old == widest_ && line.columns < old) recompute_ = true;
            widest_ = std::max(widest_, line.columns);
            text.replace(at, count, value);
        } else {
            const auto from = start(first), stop = end(last) + delta;
            for (int i = first; i <= last; ++i)
                if (lines_[i].columns == widest_) recompute_ = true;
            if (next < last) lines_.erase(lines_.begin() + next + 1, lines_.begin() + last + 1);
            if (next > last) lines_.insert(lines_.begin() + last + 1, next - last, Line{});
            text.replace(at, count, value);
            scan(text, first, from, stop);
        }
        bytes_ = text.size();
        if (delta)
            for (int i = next + 1; i < size(); ++i) lines_[i].start += delta;
    }
};
}
