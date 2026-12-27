#pragma once

#include <Alpha/Engine/UIGroup.hpp>
#include <string_view>

namespace Alpha::Engine::UI {

struct Row {
    static constexpr auto type = "Alpha.UI.Row.v1";
    float padding{}, gap{6};
};

struct Grid {
    static constexpr auto type = "Alpha.UI.Grid.v1";
    float padding{}, gap{6}, minCellWidth{80};
    unsigned columns{};
};

struct Flow {
    static constexpr auto type = "Alpha.UI.Flow.v1";
    float padding{}, gap{6};
};

struct Arrangement {
    enum Kind : unsigned char { Manual, Horizontal, Cells, Wrap };
    float padding{}, gap{}, minCellWidth{};
    unsigned columns{};
    Kind kind{};

    static constexpr bool accepts(std::string_view type) {
        return type == "Row" || type == "Grid" || type == "Flow";
    }
    static constexpr Arrangement from(Row row) { return {row.padding, row.gap, 0, 0, Horizontal}; }
    static constexpr Arrangement from(Grid grid) { return {grid.padding, grid.gap, grid.minCellWidth, grid.columns, Cells}; }
    static constexpr Arrangement from(Flow flow) { return {flow.padding, flow.gap, 0, 0, Wrap}; }
    bool operator==(const Arrangement&) const = default;
    bool valid() const {
        return padding >= 0 && padding <= 16777216 && gap >= 0 && gap <= 16777216 &&
               (kind != Cells || (minCellWidth > 0 && minCellWidth <= 16777216));
    }
    Pixels content(Pixels box, float scale) const {
        if (box.empty()) return {};
        const int dx = decoration::pixels(padding, scale, box.width / 2);
        const int dy = decoration::pixels(padding, scale, box.height / 2);
        return {box.x + dx, box.y + dy, box.width - 2 * dx, box.height - 2 * dy};
    }
};

class LayoutCursor {
    Pixels area_;
    int gap_, columns_{}, width_{}, remainder_{};
    int x_{}, y_{}, rowHeight_{}, column_{};

    void advance() {
        y_ += rowHeight_ + gap_;
        x_ = rowHeight_ = column_ = 0;
    }

public:
    LayoutCursor(const Arrangement& layout, Pixels content, float scale, unsigned count)
        : area_(content), gap_(decoration::pixels(layout.gap, scale, 16777216)) {
        if (!count || content.empty() || layout.kind == Arrangement::Wrap) return;
        columns_ = int(count);
        if (layout.kind == Arrangement::Cells) {
            const int minimum = decoration::stroke(layout.minCellWidth, scale, content.width);
            columns_ = (content.width + gap_) / (minimum + gap_);
            if (layout.columns && layout.columns < unsigned(columns_)) columns_ = int(layout.columns);
        }
        if (columns_ > 1) {
            const int maxGap = content.width < columns_ ? 0 : (content.width - columns_) / (columns_ - 1);
            if (gap_ > maxGap) gap_ = maxGap;
        }
        const int available = content.width - (columns_ - 1) * gap_;
        width_ = available / columns_;
        remainder_ = available % columns_;
    }

    Pixels next(int width, int height) {
        if (area_.empty() || y_ >= area_.height) return {};
        if (columns_) {
            if (column_ == columns_) advance();
            width = width_ + (column_ < remainder_);
        } else {
            if (width <= 0 || width > area_.width) width = area_.width;
            if (column_ && x_ + width > area_.width) advance();
        }
        if (y_ >= area_.height) return {};
        if (height <= 0) height = area_.height - y_;
        Pixels result{area_.x + x_, area_.y + y_, width, height};
        if (height > rowHeight_) rowHeight_ = height;
        x_ += width + gap_;
        ++column_;
        return result;
    }
};
}
